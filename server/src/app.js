import cors from "cors";
import express from "express";
import fs from "node:fs";
import path from "node:path";

import { loadConfig } from "./config/env.js";
import { LruTtlCache } from "./shared/cache.js";
import { createAdminGuard, errorHandler, notFoundHandler } from "./shared/errors.js";
import { WebscoutRunner } from "./shared/webscoutRunner.js";

import { CrawlerService } from "./modules/crawler/crawler.service.js";
import { createCrawlerRouter } from "./modules/crawler/crawler.routes.js";
import { createHealthRouter } from "./modules/health/health.routes.js";
import { IndexService } from "./modules/index/index.service.js";
import { createIndexRouter } from "./modules/index/index.routes.js";
import { SearchService } from "./modules/search/search.service.js";
import { createSearchRouter } from "./modules/search/search.routes.js";

export function createApp(configOverrides = {}) {
  const config = loadConfig(configOverrides);
  const runner = configOverrides.runner ?? new WebscoutRunner(config);
  const searchCache = new LruTtlCache({ maxEntries: 256, ttlMs: 30_000 });

  const indexService = new IndexService({ config, runner, searchCache });
  const searchService = new SearchService({
    config,
    runner,
    searchCache,
    liveFallback: configOverrides.liveFallback,
  });
  const crawlerService = new CrawlerService({ config, runner, searchCache });

  const app = express();

  const corsOrigins =
    config.corsOrigin === "*"
      ? "*"
      : config.corsOrigin.split(",").map((s) => s.trim()).filter(Boolean);

  app.use(cors({ origin: corsOrigins }));
  app.use(express.json({ limit: "1mb" }));

  const requireAdmin = createAdminGuard(config.adminApiKey);

  // Modular Monolith API modules
  app.use("/api/health", createHealthRouter({ runner, indexService, crawlerService }));
  app.use("/api/index", createIndexRouter(indexService, requireAdmin));
  app.use("/api/crawl", createCrawlerRouter(crawlerService, requireAdmin));
  app.use("/api", createSearchRouter(searchService));

  // Optional static React build serving for single-container deployment
  if (config.serveWeb && fs.existsSync(path.join(config.webDistDir, "index.html"))) {
    app.use(express.static(config.webDistDir));
    app.get(/^(?!\/api).*/, (_req, res) => {
      res.sendFile(path.join(config.webDistDir, "index.html"));
    });
  } else {
    app.get("/", (_req, res) => {
      res.json({
        service: "webscout-server",
        architecture: "modular-monolith",
        status: "ok",
        endpoints: {
          health: "/api/health",
          search: "/api/search?q=search+engine",
          suggest: "/api/suggest?q=se",
          stats: "/api/index/stats",
        },
      });
    });
    app.use(notFoundHandler);
  }

  app.use("/api", notFoundHandler);
  app.use(errorHandler);

  return { app, config, services: { indexService, searchService, crawlerService } };
}
