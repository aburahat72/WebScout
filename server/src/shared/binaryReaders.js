import fs from "node:fs/promises";
import path from "node:path";

const lexiconMemoryCache = new Map();

export async function readDocumentStoreStats(indexDir) {
  const idxPath = path.join(indexDir, "docs.idx");
  const fh = await fs.open(idxPath, "r");

  try {
    const header = Buffer.alloc(32);
    const { bytesRead } = await fh.read(header, 0, 32, 0);
    if (bytesRead !== 32 || header.subarray(0, 4).toString("ascii") !== "WSIX") {
      throw new Error(`Invalid docs.idx header in ${idxPath}`);
    }

    const version = header.readUInt32LE(4);
    if (version !== 1) {
      throw new Error(`Unsupported docs.idx version: ${version}`);
    }

    const documentCount = header.readUInt32LE(8);
    const totalTitleTokens = Number(header.readBigUInt64LE(16));
    const totalBodyTokens = Number(header.readBigUInt64LE(24));

    return {
      documentCount,
      totalTitleTokens,
      totalBodyTokens,
      avgTitleTokens: documentCount === 0 ? 0 : totalTitleTokens / documentCount,
      avgBodyTokens: documentCount === 0 ? 0 : totalBodyTokens / documentCount,
    };
  } finally {
    await fh.close();
  }
}

export async function readLexiconSummary(indexDir) {
  const lexPath = path.join(indexDir, "lexicon.bin");
  const stat = await fs.stat(lexPath);
  const cached = lexiconMemoryCache.get(lexPath);

  if (cached && cached.mtimeMs === stat.mtimeMs && cached.size === stat.size) {
    return cached.data;
  }

  const raw = await fs.readFile(lexPath);
  if (raw.length < 24 || raw.subarray(0, 4).toString("ascii") !== "WSLX") {
    throw new Error(`Invalid lexicon.bin header in ${lexPath}`);
  }

  const version = raw.readUInt32LE(4);
  if (version !== 1) {
    throw new Error(`Unsupported lexicon.bin version: ${version}`);
  }

  const termCount = Number(raw.readBigUInt64LE(8));
  const totalPostings = Number(raw.readBigUInt64LE(16));

  const terms = [];
  const termFreqMap = new Map();
  let offset = 24;

  for (let i = 0; i < termCount && offset + 18 <= raw.length; i++) {
    const termLen = raw.readUInt16LE(offset);
    offset += 2;

    if (offset + termLen + 16 > raw.length) {
      break;
    }

    const term = raw.subarray(offset, offset + termLen).toString("utf8");
    offset += termLen;

    const docFreq = raw.readUInt32LE(offset);
    offset += 4;
    // Skip postingsOffset (8) + postingsBytes (4).
    offset += 12;

    terms.push({ term, docFreq });
    termFreqMap.set(term, docFreq);
  }

  const topTermsByDf = [...terms]
    .sort((a, b) => b.docFreq - a.docFreq || a.term.localeCompare(b.term))
    .slice(0, 25);

  const data = {
    termCount,
    totalPostings,
    terms,
    termFreqMap,
    topTermsByDf,
  };

  lexiconMemoryCache.set(lexPath, {
    mtimeMs: stat.mtimeMs,
    size: stat.size,
    data,
  });

  return data;
}

export async function readCrawlSummary(indexDir, maxRecords = 2000) {
  const crawlPath = path.join(indexDir, "crawl.wscr");
  let raw;

  try {
    raw = await fs.readFile(crawlPath);
  } catch (err) {
    if (err.code === "ENOENT") {
      return { crawledRecords: 0, topOrigins: [], samplePages: [] };
    }
    throw err;
  }

  if (raw.length < 8 || raw.subarray(0, 4).toString("ascii") !== "WSCR") {
    return { crawledRecords: 0, topOrigins: [], samplePages: [] };
  }

  const originCounts = new Map();
  const samplePages = [];
  let offset = 8;
  let count = 0;

  while (offset + 4 <= raw.length && count < maxRecords) {
    const payloadSize = raw.readUInt32LE(offset);
    offset += 4;

    if (payloadSize === 0 || offset + payloadSize + 4 > raw.length) {
      break;
    }

    const payloadEnd = offset + payloadSize;
    let cursor = offset + 18; // urlHash(8) + statusCode(2) + fetchedAt(8)

    if (cursor + 4 <= payloadEnd) {
      const urlLen = raw.readUInt32LE(cursor);
      cursor += 4;
      const url = raw.subarray(cursor, cursor + urlLen).toString("utf8");
      cursor += urlLen;

      let title = "";
      if (cursor + 4 <= payloadEnd) {
        const canonLen = raw.readUInt32LE(cursor);
        cursor += 4 + canonLen;
        if (cursor + 4 <= payloadEnd) {
          const titleLen = raw.readUInt32LE(cursor);
          cursor += 4;
          title = raw.subarray(cursor, cursor + titleLen).toString("utf8");
        }
      }

      try {
        const parsed = new URL(url);
        originCounts.set(parsed.host, (originCounts.get(parsed.host) ?? 0) + 1);
      } catch {
        // Ignore malformed URL.
      }

      if (samplePages.length < 12) {
        samplePages.push({ url, title });
      }
    }

    offset = payloadEnd + 4; // skip checksum
    count++;
  }

  const topOrigins = [...originCounts.entries()]
    .map(([host, pages]) => ({ host, pages }))
    .sort((a, b) => b.pages - a.pages || a.host.localeCompare(b.host))
    .slice(0, 8);

  return {
    crawledRecords: count,
    topOrigins,
    samplePages,
  };
}

export function clearBinaryReaderCaches() {
  lexiconMemoryCache.clear();
}
