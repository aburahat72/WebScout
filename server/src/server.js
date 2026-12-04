import { createApp } from "./app.js";

const { app, config } = createApp();

const server = app.listen(config.port, () => {
  console.log(
    `[webscout-server] Modular monolith listening on http://localhost:${config.port} (dataDir=${config.dataDir})`
  );
});

function shutdown(signal) {
  console.log(`[webscout-server] Received ${signal}, shutting down...`);
  server.close(() => process.exit(0));
}

process.on("SIGINT", () => shutdown("SIGINT"));
process.on("SIGTERM", () => shutdown("SIGTERM"));
