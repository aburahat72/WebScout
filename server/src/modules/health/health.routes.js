import { Router } from "express";
import { asyncHandler } from "../../shared/errors.js";

export function createHealthRouter({ runner, indexService, crawlerService }) {
  const router = Router();

  router.get(
    "/",
    asyncHandler(async (_req, res) => {
      let target = null;
      let engineReady = false;
      let engineError = null;

      try {
        target = await runner.detectExecutionTarget();
        engineReady = true;
      } catch (err) {
        engineError = err.message;
      }

      const collections = await indexService.listCollections();

      res.json({
        status: engineReady ? "ok" : "degraded",
        service: "webscout-server",
        architecture: "modular-monolith",
        engine: {
          ready: engineReady,
          mode: target?.type ?? null,
          error: engineError,
        },
        collections,
        crawlRunning: crawlerService.hasRunningJob(),
        timestamp: new Date().toISOString(),
      });
    })
  );

  return router;
}
