import { Router } from "express";
import { asyncHandler } from "../../shared/errors.js";

export function createSearchRouter(searchService) {
  const router = Router();

  router.get(
    "/search",
    asyncHandler(async (req, res) => {
      const result = await searchService.search(req.query);
      res.json(result);
    })
  );

  router.get(
    "/suggest",
    asyncHandler(async (req, res) => {
      const result = await searchService.suggest(req.query);
      res.json(result);
    })
  );

  return router;
}
