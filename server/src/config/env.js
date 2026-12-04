import path from "node:path";
import { fileURLToPath } from "node:url";

const currentDir = path.dirname(fileURLToPath(import.meta.url));
export const REPO_ROOT = path.resolve(currentDir, "../../..");

export function loadConfig(overrides = {}) {
  const portRaw = overrides.port ?? process.env.PORT ?? "3001";
  const port = Number.parseInt(String(portRaw), 10);

  if (!Number.isInteger(port) || port <= 0 || port > 65535) {
    throw new Error(`Invalid PORT value: ${portRaw}`);
  }

  return {
    port,
    repoRoot: REPO_ROOT,
    dataDir: path.resolve(overrides.dataDir ?? process.env.DATA_DIR ?? path.join(REPO_ROOT, "data")),
    defaultCollection: overrides.defaultCollection ?? process.env.DEFAULT_COLLECTION ?? "index",
    corsOrigin: overrides.corsOrigin ?? process.env.CORS_ORIGIN ?? "*",
    runnerMode: overrides.runnerMode ?? process.env.WEBSCOUT_RUNNER ?? "auto",
    webscoutBin: overrides.webscoutBin ?? process.env.WEBSCOUT_BIN ?? "/workspace/build/webscout",
    dockerContainer: overrides.dockerContainer ?? process.env.WEBSCOUT_DOCKER_CONTAINER ?? "",
    containerWorkdir: overrides.containerWorkdir ?? process.env.WEBSCOUT_CONTAINER_WORKDIR ?? "/workspace",
    webDistDir: path.resolve(overrides.webDistDir ?? process.env.WEB_DIST_DIR ?? path.join(REPO_ROOT, "web/dist")),
    serveWeb:
      overrides.serveWeb !== undefined
        ? Boolean(overrides.serveWeb)
        : (process.env.SERVE_WEB ?? "true").toLowerCase() !== "false",
    adminApiKey: overrides.adminApiKey ?? process.env.ADMIN_API_KEY ?? "",
  };
}
