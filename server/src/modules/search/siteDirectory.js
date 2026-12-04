import fs from "node:fs";
import path from "node:path";

const AMBIGUOUS_SINGLE_WORDS = new Set([
  "apple",
  "map",
  "maps",
  "drive",
  "news",
  "weather",
  "health",
  "music",
  "jobs",
  "render",
  "node",
  "react",
  "pan",
  "email",
  "directions",
  "navigation",
]);

function normalizeText(value = "") {
  return String(value)
    .toLowerCase()
    .replace(/[^a-z0-9.+]+/g, " ")
    .replace(/\s+/g, " ")
    .trim();
}

export class SiteDirectory {
  constructor(repoRoot) {
    this.filePath = path.join(repoRoot, "config", "seeds", "official-sites.json");
    this.sites = this.loadSites();
  }

  loadSites() {
    try {
      const raw = fs.readFileSync(this.filePath, "utf8");
      const parsed = JSON.parse(raw);
      return Array.isArray(parsed)
        ? parsed.map((site, idx) => {
            let host = "";
            try {
              host = new URL(site.url).hostname.replace(/^www\./i, "").toLowerCase();
            } catch {
              host = "";
            }
            const normalizedAliases = (site.aliases || []).map((a) => normalizeText(a)).filter(Boolean);
            return {
              ...site,
              _id: idx,
              host,
              normalizedName: normalizeText(site.name),
              normalizedAliases,
            };
          })
        : [];
    } catch {
      return [];
    }
  }

  findMatches(rawQuery, queryIntent, limit = 3) {
    if (this.sites.length === 0) return [];

    const qNorm = normalizeText(rawQuery);
    if (!qNorm) return [];

    const scored = [];
    for (const site of this.sites) {
      let matchScore = 0;

      if (queryIntent?.isUrl && queryIntent.host) {
        const wantedHost = queryIntent.host.toLowerCase();
        if (site.host === wantedHost || site.host.endsWith(`.${wantedHost}`)) {
          matchScore = 120;
        }
      }

      if (matchScore === 0) {
        for (const alias of site.normalizedAliases) {
          if (qNorm === alias) {
            matchScore = Math.max(matchScore, 110);
          } else if (
            alias.length >= 4 &&
            !AMBIGUOUS_SINGLE_WORDS.has(alias) &&
            (qNorm.startsWith(`${alias} `) ||
              qNorm.endsWith(` ${alias}`) ||
              qNorm.includes(` ${alias} `))
          ) {
            matchScore = Math.max(matchScore, 85);
          }
        }
      }

      if (matchScore === 0 && qNorm.length >= 4 && site.host === qNorm) {
        matchScore = 105;
      }

      if (matchScore > 0) {
        scored.push({ site, matchScore });
      }
    }

    scored.sort((a, b) => b.matchScore - a.matchScore || a.site._id - b.site._id);
    return scored.slice(0, limit).map(({ site, matchScore }) => ({
      ...site,
      matchScore,
    }));
  }

  suggest(prefix, limit = 4) {
    const clean = normalizeText(prefix);
    if (clean.length < 2 || this.sites.length === 0) return [];

    const hits = [];
    for (const site of this.sites) {
      const nameStarts = site.normalizedName.startsWith(clean);
      const aliasStarts = site.normalizedAliases.some((a) => a.startsWith(clean));
      if (!nameStarts && !aliasStarts) continue;

      const label = site.name.split("·")[0].trim();
      hits.push({
        term: label,
        docFreq: null,
        source: "official-seed",
        score: aliasStarts ? 2 : 1,
      });
    }

    hits.sort((a, b) => b.score - a.score || a.term.localeCompare(b.term));
    const unique = [];
    const seen = new Set();
    for (const h of hits) {
      const k = h.term.toLowerCase();
      if (seen.has(k)) continue;
      seen.add(k);
      unique.push({ term: h.term, docFreq: null, source: h.source });
      if (unique.length >= limit) break;
    }
    return unique;
  }
}
