import crypto from "node:crypto";

export class AppError extends Error {
  constructor(statusCode, code, message, details = null) {
    super(message);
    this.name = "AppError";
    this.statusCode = statusCode;
    this.code = code;
    this.details = details;
  }
}

export function createAdminGuard(adminApiKey = "") {
  const expected = String(adminApiKey || "").trim();
  const expectedBuf = expected ? Buffer.from(expected, "utf8") : null;

  return (req, _res, next) => {
    if (!expectedBuf) {
      return next(
        new AppError(
          403,
          "ADMIN_DISABLED",
          "Crawl and index modification endpoints are disabled for public access."
        )
      );
    }

    const headerKey = req.get("x-admin-key") || "";
    const authHeader = req.get("authorization") || "";
    const bearerKey = authHeader.toLowerCase().startsWith("bearer ")
      ? authHeader.slice(7).trim()
      : "";
    const provided = headerKey || bearerKey;
    const providedBuf = Buffer.from(provided, "utf8");

    if (
      providedBuf.length !== expectedBuf.length ||
      !crypto.timingSafeEqual(providedBuf, expectedBuf)
    ) {
      return next(
        new AppError(401, "ADMIN_UNAUTHORIZED", "Valid admin credentials are required.")
      );
    }

    return next();
  };
}

export function asyncHandler(fn) {
  return (req, res, next) => {
    Promise.resolve(fn(req, res, next)).catch(next);
  };
}

export function notFoundHandler(req, _res, next) {
  next(new AppError(404, "NOT_FOUND", `Route not found: ${req.method} ${req.originalUrl}`));
}

export function errorHandler(err, _req, res, _next) {
  if (err instanceof AppError) {
    return res.status(err.statusCode).json({
      error: {
        code: err.code,
        message: err.message,
        ...(err.details ? { details: err.details } : {}),
      },
    });
  }

  const message = err?.message || "Internal server error";
  return res.status(500).json({
    error: {
      code: "INTERNAL_ERROR",
      message,
    },
  });
}
