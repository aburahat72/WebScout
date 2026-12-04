import fs from "node:fs/promises";
import path from "node:path";
import { AppError } from "../../shared/errors.js";
import {
  clearBinaryReaderCaches,
  readCrawlSummary,
  readDocumentStoreStats,
  readLexiconSummary,
} from "../../shared/binaryReaders.js";

const VALID_COLLECTION_RE = /^[a-zA-Z0-9_-]{1,64}$/;

export function sanitizeCollectionName(name, fallback = "index") {
  const chosen = (name || fallback).trim();
  if (!VALID_COLLECTION_RE.test(chosen)) {
    throw new AppError(
      400,
      "INVALID_COLLECTION",
      "Collection name may only contain letters, numbers, '-' and '_'."
    );
  }
  return chosen;
}

export class IndexService {
  constructor({ config, runner, searchCache }) {
    this.config = config;
    this.runner = runner;
    this.searchCache = searchCache;
  }

  getCollectionDir(collectionName) {
    const safeName = sanitizeCollectionName(collectionName, this.config.defaultCollection);
    return path.join(this.config.dataDir, safeName);
  }

  async listCollections() {
    let entries = [];
    try {
      entries = await fs.readdir(this.config.dataDir, { withFileTypes: true });
    } catch (err) {
      if (err.code === "ENOENT") {
        return [];
      }
      throw err;
    }

    const collections = [];
    for (const entry of entries) {
      if (!entry.isDirectory() || !VALID_COLLECTION_RE.test(entry.name)) {
        continue;
      }

      const dir = path.join(this.config.dataDir, entry.name);
      try {
        const docStats = await readDocumentStoreStats(dir);
        const lexStats = await readLexiconSummary(dir);
        collections.push({
          name: entry.name,
          documentCount: docStats.documentCount,
          termCount: lexStats.termCount,
          totalPostings: lexStats.totalPostings,
        });
      } catch {
        // Skip directories without a built index.
      }
    }

    collections.sort((a, b) => {
      if (a.name === this.config.defaultCollection) return -1;
      if (b.name === this.config.defaultCollection) return 1;
      return a.name.localeCompare(b.name);
    });

    return collections;
  }

  async getStats(collectionName) {
    const safeName = sanitizeCollectionName(collectionName, this.config.defaultCollection);
    const dir = path.join(this.config.dataDir, safeName);

    let docStats;
    let lexStats;
    try {
      [docStats, lexStats] = await Promise.all([
        readDocumentStoreStats(dir),
        readLexiconSummary(dir),
      ]);
    } catch (err) {
      if (err.code === "ENOENT") {
        throw new AppError(404, "INDEX_NOT_FOUND", `Index collection '${safeName}' was not found.`);
      }
      throw err;
    }

    const crawlSummary = await readCrawlSummary(dir);

    return {
      collection: safeName,
      ...docStats,
      termCount: lexStats.termCount,
      totalPostings: lexStats.totalPostings,
      topTerms: lexStats.topTermsByDf.slice(0, 12),
      crawledRecords: crawlSummary.crawledRecords,
      topOrigins: crawlSummary.topOrigins,
      samplePages: crawlSummary.samplePages,
    };
  }

  async rebuildIndex({ collection, stem = false, noStopWords = false, memoryMb = 64 } = {}) {
    const safeName = sanitizeCollectionName(collection, this.config.defaultCollection);
    const dir = path.join(this.config.dataDir, safeName);
    const crawlFile = path.join(dir, "crawl.wscr");

    try {
      await fs.access(crawlFile);
    } catch {
      throw new AppError(
        404,
        "CRAWL_STORE_NOT_FOUND",
        `No crawl.wscr found in collection '${safeName}'. Run a crawl first.`
      );
    }

    const target = await this.runner.detectExecutionTarget();
    const indexDirArg = target.type === "docker" ? this.runner.toContainerPath(dir) : dir;
    const inputArg = target.type === "docker" ? this.runner.toContainerPath(crawlFile) : crawlFile;

    const args = [
      "index",
      "--input",
      inputArg,
      "--index-dir",
      indexDirArg,
      "--memory-mb",
      String(Math.max(1, Math.min(1024, Number(memoryMb) || 64))),
      "--log-level",
      "warning",
    ];
    if (stem) args.push("--stem");
    if (noStopWords) args.push("--no-stopwords");

    const { stdout } = await this.runner.run(args, { timeoutMs: 120_000 });
    clearBinaryReaderCaches();
    this.searchCache.clear();

    const stats = await this.getStats(safeName);
    return {
      status: "completed",
      output: stdout.trim(),
      stats,
    };
  }
}
