# kick-auth-proxy

Kick requires an app's client secret to log in and to refresh logins. A desktop
app can't keep a secret, so Chatterino sends these requests to this proxy, a
small [Cloudflare Worker](https://developers.cloudflare.com/workers/) that adds
the secret and forwards them to Kick.

## Setup

You need [Node.js](https://nodejs.org) 22.19 or later and a Cloudflare account
(the free plan is enough). Run all commands in this directory.

1. Create an app at
   [kick.com/settings/developer](https://kick.com/settings/developer). The Kick
   account needs two-factor authentication.
   - Redirect URL: exactly `http://localhost:38275` (no trailing slash)
   - Scopes: `user:read`, `channel:read`, `channel:write`, `chat:write`,
     `moderation:ban`, `moderation:chat_message:manage`
2. Set `KICK_CLIENT_ID` in [`wrangler.toml`](./wrangler.toml) to the app's client
   ID. It's public. It's currently set to `01MAJBXB4T4DRAGN6C9STH74QE`.
3. Decide on the address **before anyone logs in**, because logins keep using the
   address they were created with. By default it's
   `https://kick-auth-proxy.<your-subdomain>.workers.dev`. If you have a domain
   on Cloudflare, prefer a custom domain: uncomment `routes` in `wrangler.toml`,
   change the pattern to your domain, and set `workers_dev = false`.
4. Install the tools, log in to Cloudflare, and deploy:

   ```sh
   npm install
   npx wrangler login
   npx wrangler secret put KICK_CLIENT_SECRET
   npx wrangler deploy
   ```

   `secret put` asks for the value; paste the client secret there. The first time,
   it also asks to create the Worker: answer yes. Never put the secret in
   `wrangler.toml`, in a CMake variable, or anywhere else in this repository.

`wrangler deploy` prints the address. To check that the proxy is up, open it in a
browser: it shows one line starting with `kick-auth-proxy:`. That page doesn't
check the secret, only a real login does.

## Build Chatterino with it

Reconfigure and rebuild with these variables. They're public, and the URL and
client ID have to be set together:

```sh
cmake -B build -DCHATTERINO_KICK_AUTH_PROXY_URL=https://kick-auth-proxy.example.workers.dev -DCHATTERINO_KICK_AUTH_PROXY_NAME=kick-auth-proxy.example.workers.dev -DCHATTERINO_KICK_CLIENT_ID=01MAJBXB4T4DRAGN6C9STH74QE
cmake --build build
```

`CHATTERINO_KICK_AUTH_PROXY_NAME` is what users see on the login page. If it's
empty, the host of the URL is used.

Accounts that are already logged in keep using their old proxy. To switch, log in
to Kick again.

## Rate limiting

`wrangler.toml` limits every IP address to about 20 requests per minute. The count
is approximate and separate for each Cloudflare location. If the limiter isn't
available, requests are let through.

With a custom domain you can add a second limit that also stops requests before
they count towards the Worker's daily quota (100,000 requests on the free plan):

1. In the Cloudflare dashboard, open the domain and go to **Security** >
   **WAF** > **Rate limiting rules** (**Security rules** in the newer dashboard)
   and create a rule.
2. Match on the URI path being equal to `/oauth/token`.
3. Count by IP, 10 requests per 10 seconds, and choose **Block** for 10 seconds.

The free plan has one such rule per domain, with those fixed 10 second periods.
These rules don't apply to `workers.dev` addresses.

## Rotate the secret

Generate a new secret in the Kick app's settings, then run
`npx wrangler secret put KICK_CLIENT_SECRET` again. It's used immediately. Logins
and refreshes fail in between, so do both right after each other. Do this at once
if the secret might have leaked.

## What the proxy can see

- It sees the login codes and the access and refresh tokens of everyone who logs
  in through it, while they pass through. Whoever controls the Cloudflare account
  could change the code to keep them, so protect that account with two-factor
  authentication.
- It stores nothing. It logs only the method, path, grant type, and status codes.
- It doesn't see passwords or chat messages. Those go directly to Kick.
- It only exchanges codes and refreshes tokens for this one app. It can't be used
  to get a token for the app itself or to reach other addresses.

## Development

`npm test` runs the tests. They need no network, account, or `npm install`.
`npx wrangler dev` runs the proxy locally with the secret from `.dev.vars` (see
`.dev.vars.example`).
