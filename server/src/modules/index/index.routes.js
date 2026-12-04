import { Router } from "express";
import { asyncHandler } from "../../shared/errors.js";

export function createIndexRouter(indexService, requireAdmin) {
  const router = Router();

  router.get(
    "/collections",
    asyncHandler(async (_req, res) => {
      const collections = await indexService.listCollections();
      res.json({ collections });
    })
  );

  router.get(
    "/stats",
    asyncHandler(async (req, res) => {
      const stats = await indexService.getStats(req.query.collection);
      res.json(stats);
    })
  );

  router.post(
    "/rebuild",
    requireAdmin || ((_req, _res, next) => next()),
    asyncHandler(async (req, res) => {
      const result = await indexService.rebuildIndex(req.body ?? {});
      res.json(result);
    })
  );

  return router;
}
