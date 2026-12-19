// Command Engine Studio log receiver (R-0691/R-0692): a Cloudflare Worker that stores what installed studios send, in an R2 bucket.
//   POST /v1/events   newline-separated JSON events (only from studios whose person said yes)
//   POST /v1/report   a zip someone sent with Send report
//   GET  /v1/list?prefix=events/2026-12-19/   and   GET /v1/get?key=...   for us, with  Authorization: Bearer <READ_TOKEN>
// Bindings (wrangler.toml): LOGS = the R2 bucket; secret READ_TOKEN. Nothing here identifies a person: the install id is random.
const MAX_EVENTS = 1 << 20, MAX_REPORT = 20 << 20;

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    const day = new Date().toISOString().slice(0, 10);
    const install = (request.headers.get("X-Install") || "unknown").replace(/[^0-9a-f]/g, "").slice(0, 32) || "unknown";
    const id = crypto.randomUUID();
    if (request.method === "POST" && url.pathname === "/v1/events") {
      const body = await request.arrayBuffer();
      if (body.byteLength > MAX_EVENTS) return new Response("too large", { status: 413 });
      const text = new TextDecoder().decode(body);
      // keep only lines that are JSON objects with a kind
      const lines = text.split("\n").filter((line) => { try { const o = JSON.parse(line); return o && typeof o.kind === "string"; } catch { return false; } });
      if (!lines.length) return new Response("no events", { status: 400 });
      await env.LOGS.put(`events/${day}/${install}/${id}.jsonl`, lines.join("\n") + "\n", { httpMetadata: { contentType: "application/x-ndjson" } });
      return Response.json({ stored: lines.length });
    }
    if (request.method === "POST" && url.pathname === "/v1/report") {
      const body = await request.arrayBuffer();
      if (body.byteLength > MAX_REPORT) return new Response("too large", { status: 413 });
      await env.LOGS.put(`reports/${day}/${install}/${id}.zip`, body, { httpMetadata: { contentType: "application/zip" } });
      return Response.json({ report: id });
    }
    if (request.method === "GET" && url.pathname.startsWith("/v1/")) {
      if (!env.READ_TOKEN || request.headers.get("Authorization") !== `Bearer ${env.READ_TOKEN}`) return new Response("no", { status: 401 });
      if (url.pathname === "/v1/list") {
        const listed = await env.LOGS.list({ prefix: url.searchParams.get("prefix") || "", cursor: url.searchParams.get("cursor") || undefined, limit: 1000 });
        return Response.json({ keys: listed.objects.map((o) => ({ key: o.key, size: o.size })), cursor: listed.truncated ? listed.cursor : null });
      }
      if (url.pathname === "/v1/get") {
        const object = await env.LOGS.get(url.searchParams.get("key") || "");
        return object ? new Response(object.body) : new Response("none", { status: 404 });
      }
    }
    return new Response("Command Engine Studio logs", { status: 404 });
  },
};
