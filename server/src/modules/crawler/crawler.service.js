import crypto from "node:crypto";
import fs from "node:fs/promises";
import path from "node:path";
import { AppError } from "../../shared/errors.js";
import { clearBinaryReaderCaches } from "../../shared/binaryReaders.js";
import { sanitizeCollectionName } from "../index/index.service.js";

function validateSeedUrls(urls) {
  if (!Array.isArray(urls) || urls.length === 0) {
    throw new AppError(400, "INVALID_SEEDS", "Provide at least one HTTP or HTTPS seed URL.");
  }
  if (urls.length > 500) {
    throw new AppError(400, "TOO_MANY_SEEDS", "A maximum of 500 seed URLs is allowed per crawl job.");
  }

  return urls.map((raw) => {
    const trimmed = String(raw || "").trim();
    let parsed;
    try {
      parsed = new URL(trimmed);
    } catch {
      throw new AppError(400, "INVALID_URL", `Invalid seed URL: ${trimmed}`);
    }
    if (parsed.protocol !== "http:" && parsed.protocol !== "https:") {
      throw new AppError(400, "INVALID_URL", `Only HTTP/HTTPS URLs are supported: ${trimmed}`);
    }
    return parsed.toString();
  });
}

function parseCrawlStatsFromStdout(stdout) {
  const num = (label) => {
    const m = stdout.match(new RegExp(`${label}:\\s+(\\d+)`));
    return m ? Number.parseInt(m[1], 10) : null;
  };

  return {
    pagesFetched: num("Pages fetched"),
    pagesFailed: num("Pages failed"),
    robotsSkipped: num("Robots skipped"),
    linksEnqueued: num("Links enqueued"),
    documentsIndexed: num("Documents"),
    uniqueTerms: num("Unique terms"),
    totalPostings: num("Total postings"),
  };
}

export class CrawlerService {
  constructor({ config, runner, searchCache }) {
    this.config = config;
    this.runner = runner;
    this.searchCache = searchCache;
    this.jobs = new Map();
    this.jobOrder = [];
  }

  listJobs() {
    return [...this.jobOrder].reverse().map((id) => this.jobs.get(id));
  }

  async listSeedPresets() {
    const seedsDir = path.join(this.config.repoRoot, "config", "seeds");
    let files = [];
    try {
      files = await fs.readdir(seedsDir);
    } catch {
      return [];
    }

    const presets = [];
    for (const file of files.sort()) {
      if (!file.endsWith(".txt")) continue;
      const content = await fs.readFile(path.join(seedsDir, file), "utf8");
      const urls = content
        .split(/\r?\n/)
        .map((line) => line.trim())
        .filter((line) => line && !line.startsWith("#"));
      const id = file.replace(/\.txt$/i, "");
      presets.push({
        id,
        label:
          id === "essential-web"
            ? `Essential Global & India (${urls.length})`
            : id === "general-knowledge"
              ? `Tech & Knowledge (${urls.length})`
              : id === "uidai"
                ? "UIDAI Portal (EN)"
                : id,
        collection: id === "uidai" ? "uidai" : "index",
        urls,
      });
    }
    return presets;
  }

  getJob(jobId) {
    const job = this.jobs.get(jobId);
    if (!job) {
      throw new AppError(404, "JOB_NOT_FOUND", `Crawl job '${jobId}' was not found.`);
    }
    return job;
  }

  hasRunningJob() {
    for (const job of this.jobs.values()) {
      if (job.status === "running") return true;
    }
    return false;
  }

  async startCrawl(payload = {}) {
    if (this.hasRunningJob()) {
      throw new AppError(
        409,
        "CRAWL_IN_PROGRESS",
        "A crawl job is already running. Wait for it to finish before starting another."
      );
    }

    const seeds = validateSeedUrls(payload.seedUrls);
    const collection = sanitizeCollectionName(payload.collection, this.config.defaultCollection);
    const maxPages = Math.max(1, Math.min(500, Number.parseInt(payload.maxPages ?? 30, 10) || 30));
    const maxDepth = Math.max(0, Math.min(5, Number.parseInt(payload.maxDepth ?? 2, 10) || 2));
    const threads = Math.max(1, Math.min(8, Number.parseInt(payload.threads ?? 2, 10) || 2));
    const delayMs = Math.max(50, Math.min(10_000, Number.parseInt(payload.delayMs ?? 300, 10) || 300));
    const sameOrigin = payload.sameOrigin !== false;
    const ignoreRobots = payload.ignoreRobots === true;
    const autoIndex = payload.autoIndex !== false;
    const stem = payload.stem === true;
    const noStopWords = payload.noStopWords === true;

    const indexDir = path.join(this.config.dataDir, collection);
    const target = await this.runner.detectExecutionTarget();
    const indexDirArg = target.type === "docker" ? this.runner.toContainerPath(indexDir) : indexDir;

    const args = [
      "crawl",
      ...seeds,
      "--index-dir",
      indexDirArg,
      "--max-pages",
      String(maxPages),
      "--max-depth",
      String(maxDepth),
      "--threads",
      String(threads),
      "--delay-ms",
      String(delayMs),
      "--log-level",
      "info",
    ];
    if (sameOrigin) args.push("--same-origin");
    if (ignoreRobots) args.push("--ignore-robots");
    if (autoIndex) args.push("--auto-index");
    if (stem) args.push("--stem");
    if (noStopWords) args.push("--no-stopwords");

    const jobId = crypto.randomUUID().slice(0, 8);
    const job = {
      id: jobId,
      collection,
      seeds,
      options: { maxPages, maxDepth, threads, delayMs, sameOrigin, ignoreRobots, autoIndex },
      status: "running",
      startedAt: new Date().toISOString(),
      finishedAt: null,
      logs: [],
      stats: null,
      error: null,
    };

    this.jobs.set(jobId, job);
    this.jobOrder.push(jobId);
    if (this.jobOrder.length > 20) {
      const oldest = this.jobOrder.shift();
      this.jobs.delete(oldest);
    }

    // Run asynchronously so the UI can poll live progress.
    this.runner
      .spawnManaged(args, {
        onLog: (chunk) => {
          const lines = chunk.split(/\r?\n/).filter(Boolean);
          for (const line of lines) {
            job.logs.push(line);
            if (job.logs.length > 100) {
              job.logs.shift();
            }
          }
        },
      })
      .then(({ exitCode, stdout, stderr }) => {
        job.finishedAt = new Date().toISOString();
        if (exitCode === 0) {
          job.status = "completed";
          job.stats = parseCrawlStatsFromStdout(stdout);
          clearBinaryReaderCaches();
          this.searchCache.clear();
        } else {
          job.status = "failed";
          job.error = stderr.trim() || `Crawl exited with code ${exitCode}`;
        }
      })
      .catch((err) => {
        job.finishedAt = new Date().toISOString();
        job.status = "failed";
        job.error = err.message;
      });

    return job;
  }
}
