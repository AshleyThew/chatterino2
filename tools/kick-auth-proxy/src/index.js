// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

// Kick requires the client secret when exchanging and refreshing tokens. A
// desktop app can't keep one, so it sends these two requests here and this
// worker adds the secret. Nothing is stored, and request/response bodies must
// never be logged.

const UPSTREAM_URL = "https://id.kick.com/oauth/token";
const REDIRECT_URI = "http://localhost:38275";
const MAX_BODY_BYTES = 8 * 1024;
const UPSTREAM_TIMEOUT_MS = 15_000;

const DESCRIPTION =
  "kick-auth-proxy: completes Kick logins for a desktop chat client. It does not store any data.\n";

/** The fields (besides grant_type and client_id) of each allowed grant. */
const GRANT_FIELDS = new Map([
  ["authorization_code", ["code", "code_verifier", "redirect_uri"]],
  ["refresh_token", ["refresh_token"]],
]);

class RequestError extends Error {
  constructor(status, error, message, headers = {}) {
    super(message);
    this.status = status;
    this.error = error;
    this.headers = headers;
  }
}

function badRequest(message) {
  return new RequestError(400, "invalid_request", message);
}

function errorResponse({ status, error, message, headers }) {
  return new Response(JSON.stringify({ error, message }), {
    status,
    headers: {
      "Content-Type": "application/json",
      "Cache-Control": "no-store",
      ...headers,
    },
  });
}

/** Reads the body, but never buffers more than MAX_BODY_BYTES. */
async function readBody(request) {
  const tooLarge = () =>
    new RequestError(413, "invalid_request", "Request body is too large");

  if (Number(request.headers.get("Content-Length")) > MAX_BODY_BYTES) {
    throw tooLarge();
  }

  const decoder = new TextDecoder();
  let size = 0;
  let text = "";
  // The length above is optional and set by the caller, so count as well.
  for await (const chunk of request.body ?? []) {
    size += chunk.byteLength;
    if (size > MAX_BODY_BYTES) {
      throw tooLarge();
    }
    text += decoder.decode(chunk, { stream: true });
  }
  return text + decoder.decode();
}

/** Validates the form and builds the one that's sent to Kick. */
function buildUpstreamForm(form, env) {
  const grantType = form.get("grant_type");
  const fields = GRANT_FIELDS.get(grantType);
  // This must stay an allow list: 'client_credentials' would hand out tokens
  // for the app itself.
  if (!fields) {
    throw new RequestError(
      400,
      "unsupported_grant_type",
      "Unsupported 'grant_type'"
    );
  }

  const seen = new Set();
  for (const name of form.keys()) {
    if (
      name !== "grant_type" &&
      name !== "client_id" &&
      !fields.includes(name)
    ) {
      throw badRequest("Unexpected field in request");
    }
    if (seen.has(name)) {
      throw badRequest(`Duplicate '${name}'`);
    }
    seen.add(name);
  }

  if (form.has("client_id") && form.get("client_id") !== env.KICK_CLIENT_ID) {
    throw badRequest("Wrong 'client_id' for this proxy");
  }

  const upstream = new URLSearchParams({
    grant_type: grantType,
    client_id: env.KICK_CLIENT_ID,
    client_secret: env.KICK_CLIENT_SECRET,
  });
  for (const name of fields) {
    const value = form.get(name);
    if (!value) {
      throw badRequest(`Missing '${name}'`);
    }
    upstream.set(name, value);
  }
  if (
    fields.includes("redirect_uri") &&
    form.get("redirect_uri") !== REDIRECT_URI
  ) {
    throw badRequest("Wrong 'redirect_uri'");
  }
  return upstream;
}

/**
 * IPv6 users usually control a whole /64, so limiting single addresses would be
 * pointless.
 */
export function rateLimitKey(ip) {
  if (!ip.includes(":") || ip.includes(".")) {
    return ip;
  }
  const [head, tail] = ip.split("::");
  const groups = head ? head.split(":") : [];
  if (tail !== undefined) {
    const tailGroups = tail ? tail.split(":") : [];
    while (groups.length + tailGroups.length < 8) {
      groups.push("0");
    }
    groups.push(...tailGroups);
  }
  return groups
    .slice(0, 4)
    .map((group) => parseInt(group, 16).toString(16))
    .join(":");
}

async function checkRateLimit(request, env) {
  const ip = request.headers.get("CF-Connecting-IP");
  if (!env.RATE_LIMITER || !ip) {
    return;
  }
  let success = true;
  try {
    ({ success } = await env.RATE_LIMITER.limit({ key: rateLimitKey(ip) }));
  } catch {
    // Fail open: a broken limiter shouldn't log everyone out.
  }
  if (!success) {
    throw new RequestError(
      429,
      "rate_limited",
      "Too many requests, try again in a minute",
      { "Retry-After": "60" }
    );
  }
}

async function handleToken(request, env, log) {
  if (request.method !== "POST") {
    throw new RequestError(405, "invalid_request", "Method not allowed", {
      Allow: "POST",
    });
  }
  // Browsers always add this to POST requests, the desktop client never does.
  // Without CORS headers other sites can't read responses, but they could still
  // send requests.
  if (request.headers.has("Origin")) {
    throw new RequestError(403, "invalid_request", "Not usable from browsers");
  }
  await checkRateLimit(request, env);

  if (!env.KICK_CLIENT_ID || !env.KICK_CLIENT_SECRET) {
    throw new RequestError(500, "server_error", "The proxy is not configured");
  }

  const contentType = request.headers.get("Content-Type") ?? "";
  if (
    contentType.split(";")[0].trim().toLowerCase() !==
    "application/x-www-form-urlencoded"
  ) {
    throw new RequestError(
      415,
      "invalid_request",
      "Expected application/x-www-form-urlencoded"
    );
  }

  const form = new URLSearchParams(await readBody(request));
  const body = buildUpstreamForm(form, env);
  log.grant = body.get("grant_type");

  let upstream;
  try {
    upstream = await fetch(UPSTREAM_URL, {
      method: "POST",
      headers: {
        "Content-Type": "application/x-www-form-urlencoded",
        Accept: "application/json",
      },
      body: body.toString(),
      // Never send the secret anywhere else.
      redirect: "manual",
      signal: AbortSignal.timeout(UPSTREAM_TIMEOUT_MS),
    });
  } catch {
    throw new RequestError(502, "server_error", "Could not reach Kick");
  }
  log.upstream = upstream.status;
  if (upstream.status >= 300 && upstream.status < 400) {
    throw new RequestError(
      502,
      "server_error",
      "Unexpected redirect from Kick"
    );
  }

  // Deliberately not copying other headers (such as cookies).
  return new Response(upstream.body, {
    status: upstream.status,
    headers: {
      "Content-Type":
        upstream.headers.get("Content-Type") ?? "application/json",
      "Cache-Control": "no-store",
      "X-Content-Type-Options": "nosniff",
    },
  });
}

function handleIndex(request) {
  if (request.method !== "GET" && request.method !== "HEAD") {
    throw new RequestError(405, "invalid_request", "Method not allowed", {
      Allow: "GET, HEAD",
    });
  }
  return new Response(request.method === "HEAD" ? null : DESCRIPTION, {
    headers: {
      "Content-Type": "text/plain; charset=utf-8",
      "Cache-Control": "no-store",
    },
  });
}

export default {
  async fetch(request, env) {
    const { pathname } = new URL(request.url);
    // Only values from fixed sets are logged, so nothing sent by a caller can
    // end up in here.
    const log = { method: request.method, path: "other" };

    let response;
    try {
      if (pathname === "/oauth/token") {
        log.path = pathname;
        response = await handleToken(request, env, log);
      } else if (pathname === "/") {
        log.path = pathname;
        response = handleIndex(request);
      } else {
        throw new RequestError(404, "not_found", "Not found");
      }
    } catch (error) {
      response = errorResponse(
        error instanceof RequestError
          ? error
          : new RequestError(500, "server_error", "Internal error")
      );
    }

    log.status = response.status;
    console.log(JSON.stringify(log));
    return response;
  },
};
