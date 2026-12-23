// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

import assert from "node:assert/strict";
import { afterEach, beforeEach, describe, it, mock } from "node:test";

import worker, { rateLimitKey } from "../src/index.js";

const SECRET = "test-only-secret";
const ENV = { KICK_CLIENT_ID: "test-client", KICK_CLIENT_SECRET: SECRET };
const FORM = "application/x-www-form-urlencoded";

const CODE_GRANT = {
  grant_type: "authorization_code",
  client_id: "test-client",
  redirect_uri: "http://localhost:38275",
  code_verifier: "the-verifier",
  code: "the-code",
};
const REFRESH_GRANT = {
  grant_type: "refresh_token",
  client_id: "test-client",
  refresh_token: "the-refresh-token",
};

let upstream;
let logs;

beforeEach(() => {
  upstream = mock.method(globalThis, "fetch", async () =>
    Response.json({ access_token: "a", refresh_token: "r", expires_in: 7200 })
  );
  logs = mock.method(console, "log", () => {});
});

afterEach(() => mock.restoreAll());

async function send(path, init, env = ENV) {
  const res = await worker.fetch(
    new Request(`https://proxy.example${path}`, init),
    env
  );
  const text = await res.text();
  assert.ok(!text.includes(SECRET), "secret in body");
  assert.ok(!JSON.stringify([...res.headers]).includes(SECRET));
  assert.equal(res.headers.get("Cache-Control"), "no-store");
  for (const name of res.headers.keys()) {
    assert.ok(!name.startsWith("access-control-"), name);
  }
  return { status: res.status, headers: res.headers, text };
}

function post(fields, { headers, env } = {}) {
  return send(
    "/oauth/token",
    {
      method: "POST",
      headers: { "Content-Type": FORM, ...headers },
      body: new URLSearchParams(fields).toString(),
    },
    env
  );
}

function sentForm() {
  assert.equal(upstream.mock.callCount(), 1);
  const [url, init] = upstream.mock.calls[0].arguments;
  assert.equal(url, "https://id.kick.com/oauth/token");
  assert.equal(init.method, "POST");
  assert.equal(init.redirect, "manual");
  assert.equal(init.headers["Content-Type"], FORM);
  return Object.fromEntries(new URLSearchParams(init.body));
}

async function assertRejected(promise, status) {
  const res = await promise;
  assert.equal(res.status, status, res.text);
  assert.equal(upstream.mock.callCount(), 0);
  // The client shows 'message' to the user.
  assert.ok(JSON.parse(res.text).message);
  return res;
}

describe("allowed grants", () => {
  it("exchanges a code", async () => {
    const res = await post(CODE_GRANT);
    assert.equal(res.status, 200);
    assert.deepEqual(JSON.parse(res.text), {
      access_token: "a",
      refresh_token: "r",
      expires_in: 7200,
    });
    assert.deepEqual(sentForm(), { ...CODE_GRANT, client_secret: SECRET });
  });

  it("refreshes a token", async () => {
    assert.equal((await post(REFRESH_GRANT)).status, 200);
    assert.deepEqual(sentForm(), { ...REFRESH_GRANT, client_secret: SECRET });
  });

  it("adds a missing client_id", async () => {
    const { client_id, ...fields } = REFRESH_GRANT;
    assert.equal((await post(fields)).status, 200);
    assert.equal(sentForm().client_id, client_id);
  });

  it("accepts a charset and the size of real requests", async () => {
    // The client generates a verifier from 1024 random bytes
    const fields = { ...CODE_GRANT, code_verifier: "v".repeat(1366) };
    const headers = { "Content-Type": `${FORM}; charset=UTF-8` };
    assert.equal((await post(fields, { headers })).status, 200);
    assert.equal(sentForm().code_verifier, fields.code_verifier);
  });

  it("keeps special characters intact", async () => {
    await post({ ...REFRESH_GRANT, refresh_token: "a+b/c=&client_id=x é" });
    assert.equal(sentForm().refresh_token, "a+b/c=&client_id=x é");
  });
});

describe("field validation", () => {
  const cases = {
    "caller-supplied secret": { ...REFRESH_GRANT, client_secret: "x" },
    "unknown field": { ...REFRESH_GRANT, scope: "user:read" },
    "field of the other grant": { ...REFRESH_GRANT, code: "x" },
    "other client_id": { ...REFRESH_GRANT, client_id: "x" },
    "other redirect_uri": {
      ...CODE_GRANT,
      redirect_uri: "https://evil.example",
    },
    "redirect_uri with a suffix": {
      ...CODE_GRANT,
      redirect_uri: "http://localhost:38275/",
    },
    "empty refresh_token": { ...REFRESH_GRANT, refresh_token: "" },
    "client_credentials grant": {
      grant_type: "client_credentials",
      client_id: "test-client",
    },
    "password grant": { grant_type: "password" },
    "no grant": { refresh_token: "x" },
    "duplicate field": [
      ...Object.entries(REFRESH_GRANT),
      ["refresh_token", "x"],
    ],
    "duplicate grant_type": [
      ...Object.entries(REFRESH_GRANT),
      ["grant_type", "client_credentials"],
    ],
  };
  for (const name of ["code", "code_verifier", "redirect_uri"]) {
    const { [name]: _, ...fields } = CODE_GRANT;
    cases[`missing ${name}`] = fields;
  }
  for (const [name, fields] of Object.entries(cases)) {
    it(`rejects: ${name}`, () => assertRejected(post(fields), 400));
  }
});

describe("request validation", () => {
  it("rejects other content types", async () => {
    for (const type of [
      "application/json",
      "text/plain",
      "multipart/form-data",
    ]) {
      const headers = { "Content-Type": type };
      await assertRejected(post(REFRESH_GRANT, { headers }), 415);
    }
  });

  it("rejects large bodies", () =>
    assertRejected(
      post({ ...REFRESH_GRANT, refresh_token: "x".repeat(8192) }),
      413
    ));

  it("rejects a large declared length", () =>
    assertRejected(
      post(REFRESH_GRANT, { headers: { "Content-Length": "8193" } }),
      413
    ));

  it("stops reading large bodies without a length", async () => {
    let pulls = 0;
    const body = new ReadableStream({
      pull(controller) {
        pulls++;
        controller.enqueue(new Uint8Array(4096).fill(0x61));
      },
    });
    const init = {
      method: "POST",
      headers: { "Content-Type": FORM },
      body,
      duplex: "half",
    };
    await assertRejected(send("/oauth/token", init), 413);
    assert.ok(pulls < 10);
  });

  it("rejects an empty body", () =>
    assertRejected(
      send("/oauth/token", {
        method: "POST",
        headers: { "Content-Type": FORM },
      }),
      400
    ));

  it("rejects browsers", async () => {
    const headers = { Origin: "https://evil.example" };
    await assertRejected(post(REFRESH_GRANT, { headers }), 403);
    await assertRejected(
      send("/oauth/token", { method: "OPTIONS", headers }),
      405
    );
  });

  it("rejects other methods", async () => {
    for (const method of ["GET", "PUT", "DELETE", "PATCH"]) {
      const res = await assertRejected(send("/oauth/token", { method }), 405);
      assert.equal(res.headers.get("Allow"), "POST");
    }
    await assertRejected(send("/", { method: "POST" }), 405);
  });

  it("rejects other routes", async () => {
    for (const path of [
      "/oauth/token/",
      "//oauth/token",
      "/oauth/revoke",
      "/oauth/token/introspect",
      "/OAuth/Token",
      "/favicon.ico",
    ]) {
      await assertRejected(send(path, { method: "POST" }), 404);
    }
  });

  it("fails if it isn't configured", async () => {
    const env = { KICK_CLIENT_ID: "test-client" };
    await assertRejected(post(REFRESH_GRANT, { env }), 500);
    await assertRejected(
      post(REFRESH_GRANT, { env: { KICK_CLIENT_SECRET: SECRET } }),
      500
    );
  });
});

describe("upstream", () => {
  it("passes errors through", async () => {
    const body = '{"error":  "invalid_grant"}';
    upstream.mock.mockImplementation(
      async () =>
        new Response(body, {
          status: 401,
          headers: {
            "Content-Type": "application/json; charset=utf-8",
            "Set-Cookie": "a=b",
            "Access-Control-Allow-Origin": "*",
          },
        })
    );
    const res = await post(REFRESH_GRANT);
    assert.equal(res.status, 401);
    assert.equal(res.text, body);
    assert.equal(
      res.headers.get("Content-Type"),
      "application/json; charset=utf-8"
    );
    assert.equal(res.headers.get("Set-Cookie"), null);
  });

  it("doesn't follow or forward redirects", async () => {
    upstream.mock.mockImplementation(
      async () =>
        new Response(null, {
          status: 307,
          headers: { Location: "https://evil.example" },
        })
    );
    const res = await post(REFRESH_GRANT);
    assert.equal(res.status, 502);
    assert.equal(res.headers.get("Location"), null);
  });

  it("handles network errors without leaking them", async () => {
    upstream.mock.mockImplementation(async () => {
      throw new Error(`failed: client_secret=${SECRET}`);
    });
    assert.equal((await post(REFRESH_GRANT)).status, 502);
  });
});

describe("rate limiting", () => {
  const headers = { "CF-Connecting-IP": "203.0.113.7" };

  it("rejects when the limit is reached", async () => {
    const limit = mock.fn(async () => ({ success: false }));
    const env = { ...ENV, RATE_LIMITER: { limit } };
    const res = await assertRejected(
      post(REFRESH_GRANT, { headers, env }),
      429
    );
    assert.equal(res.headers.get("Retry-After"), "60");
    assert.deepEqual(limit.mock.calls[0].arguments, [{ key: "203.0.113.7" }]);
  });

  it("allows requests below the limit", async () => {
    const env = {
      ...ENV,
      RATE_LIMITER: { limit: async () => ({ success: true }) },
    };
    assert.equal((await post(REFRESH_GRANT, { headers, env })).status, 200);
  });

  it("fails open", async () => {
    const limit = async () => {
      throw new Error("broken");
    };
    const env = { ...ENV, RATE_LIMITER: { limit } };
    assert.equal((await post(REFRESH_GRANT, { headers, env })).status, 200);
    assert.equal((await post(REFRESH_GRANT, { headers })).status, 200);
  });

  it("groups IPv6 addresses by /64", () => {
    assert.equal(rateLimitKey("2001:db8:1:2:3:4:5:6"), "2001:db8:1:2");
    assert.equal(rateLimitKey("2001:0db8:1:2::9"), "2001:db8:1:2");
    assert.equal(rateLimitKey("2001:db8::1"), "2001:db8:0:0");
    assert.equal(rateLimitKey("::1"), "0:0:0:0");
  });
});

describe("index", () => {
  it("describes itself", async () => {
    const res = await send("/", {});
    assert.equal(res.status, 200);
    assert.match(res.headers.get("Content-Type"), /^text\/plain/);
    assert.match(res.text, /^kick-auth-proxy: [^\n]+\n$/);
    assert.equal((await send("/", { method: "HEAD" })).text, "");
  });
});

describe("logging", () => {
  it("only logs metadata", async () => {
    await post(CODE_GRANT);
    await post({ grant_type: "leak-me", refresh_token: "the-refresh-token" });
    await send("/leak-me?code=the-code", {});
    assert.deepEqual(
      logs.mock.calls.map((call) => JSON.parse(call.arguments[0])),
      [
        {
          method: "POST",
          path: "/oauth/token",
          grant: "authorization_code",
          upstream: 200,
          status: 200,
        },
        { method: "POST", path: "/oauth/token", status: 400 },
        { method: "GET", path: "other", status: 404 },
      ]
    );
  });
});
