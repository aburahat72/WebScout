import { Router } from "express";
import { asyncHandler } from "../../shared/errors.js";

export function createCrawlerRouter(crawlerService, requireAdmin) {
  const router = Router();

  if (requireAdmin) {
    router.use(requireAdmin);
  }

  router.get(
    "/",
    asyncHandler(async (_req, res) => {
      res.json({ jobs: crawlerService.listJobs() });
    })
  );

  router.get(
    "/presets",
    asyncHandler(async (_req, res) => {
      const presets = await crawlerService.listSeedPresets();
      res.json({ presets });
    })
  );

  router.get(
    "/:jobId",
    asyncHandler(async (req, res) => {
      res.json({ job: crawlerService.getJob(req.params.jobId) });
    })
  );

  router.post(
    "/",
    asyncHandler(async (req, res) => {
      const job = await crawlerService.startCrawl(req.body ?? {});
      res.status(202).json({ job });
    })
  );

  return router;
}
