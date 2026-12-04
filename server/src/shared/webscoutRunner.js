import { execFile, spawn } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import { promisify } from "node:util";

const execFileAsync = promisify(execFile);

export class WebscoutRunner {
  constructor(config) {
    this.config = config;
    this.resolvedContainer = config.dockerContainer || "";
  }

  toContainerPath(hostPath) {
    const rel = path.relative(this.config.repoRoot, hostPath);
    if (rel.startsWith("..") || path.isAbsolute(rel)) {
      throw new Error(`Path must reside inside repository root: ${hostPath}`);
    }
    const posixRel = rel.split(path.sep).join("/");
    return posixRel ? `${this.config.containerWorkdir}/${posixRel}` : this.config.containerWorkdir;
  }

  async detectExecutionTarget() {
    const mode = this.config.runnerMode;

    if (mode === "local" || (mode === "auto" && process.platform !== "win32" && fs.existsSync(this.config.webscoutBin))) {
      return { type: "local", bin: this.config.webscoutBin };
    }

    if (this.resolvedContainer) {
      return { type: "docker", container: this.resolvedContainer };
    }

    const { stdout } = await execFileAsync("docker", ["ps", "--format", "{{.Names}}"], {
      timeout: 4000,
    });

    const containers = stdout
      .split(/\r?\n/)
      .map((s) => s.trim())
      .filter(Boolean);

    for (const name of containers) {
      try {
        await execFileAsync(
          "docker",
          ["exec", name, "test", "-x", this.config.webscoutBin],
          { timeout: 3000 }
        );
        this.resolvedContainer = name;
        return { type: "docker", container: name };
      } catch {
        // Try next running container.
      }
    }

    throw new Error(
      "No running WebScout binary or Docker container found. Start your DevContainer or set WEBSCOUT_BIN."
    );
  }

  mapArgs(args, target) {
    if (target.type === "local") {
      return args;
    }
    return args;
  }

  async run(args, { timeoutMs = 15_000 } = {}) {
    const target = await this.detectExecutionTarget();

    if (target.type === "local") {
      return execFileAsync(target.bin, args, {
        timeout: timeoutMs,
        maxBuffer: 10 * 1024 * 1024,
      });
    }

    return execFileAsync(
      "docker",
      ["exec", target.container, this.config.webscoutBin, ...args],
      {
        timeout: timeoutMs,
        maxBuffer: 10 * 1024 * 1024,
      }
    );
  }

  async spawnManaged(args, { onLog } = {}) {
    const target = await this.detectExecutionTarget();

    const child =
      target.type === "local"
        ? spawn(target.bin, args, { stdio: ["ignore", "pipe", "pipe"] })
        : spawn("docker", ["exec", target.container, this.config.webscoutBin, ...args], {
            stdio: ["ignore", "pipe", "pipe"],
          });

    let stdout = "";
    let stderr = "";

    child.stdout.on("data", (chunk) => {
      const text = chunk.toString("utf8");
      stdout += text;
      onLog?.(text);
    });

    child.stderr.on("data", (chunk) => {
      const text = chunk.toString("utf8");
      stderr += text;
      onLog?.(text);
    });

    const exitCode = await new Promise((resolve, reject) => {
      child.on("error", reject);
      child.on("close", resolve);
    });

    return { exitCode, stdout, stderr };
  }
}
