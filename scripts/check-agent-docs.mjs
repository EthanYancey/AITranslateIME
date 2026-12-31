#!/usr/bin/env node
// Enforces the AITranslateIME root AGENTS.md contract: at most 21 lines, only
// purpose / verification / documentation routes, and no broken local route.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const scriptRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const root = path.resolve(process.argv[2] || scriptRoot);
const agentsPath = path.join(root, 'AGENTS.md');
const errors = [];

function fail(message) {
  errors.push(message);
}

function read(file) {
  return fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n');
}

function githubAnchor(heading) {
  return heading
    .trim()
    .toLowerCase()
    .replace(/`/g, '')
    .replace(/\[([^\]]+)\]\([^)]*\)/g, '$1')
    .replace(/[^\p{L}\p{N}\s_-]/gu, '')
    .replace(/\s+/g, '-');
}

function markdownAnchors(text) {
  const anchors = new Set();
  for (const line of text.split('\n')) {
    const match = /^#{1,6}\s+(.+?)\s*#*$/.exec(line);
    if (match) anchors.add(githubAnchor(match[1]));
  }
  return anchors;
}

if (!fs.existsSync(agentsPath)) {
  fail('AGENTS.md is missing');
} else {
  const raw = read(agentsPath);
  const lines = raw.endsWith('\n') ? raw.slice(0, -1).split('\n') : raw.split('\n');
  if (lines.length > 21) fail(`AGENTS.md has ${lines.length} lines; maximum is 21`);

  const allowedSections = new Set(['## Purpose', '## Verify', '## Docs']);
  for (const [index, line] of lines.entries()) {
    if (/^##\s/.test(line) && !allowedSections.has(line.trim())) {
      fail(`AGENTS.md:${index + 1}: root rules may only contain Purpose, Verify and Docs sections`);
    }
  }

  const linkPattern = /\[[^\]]+\]\(([^)]+)\)/g;
  for (const match of raw.matchAll(linkPattern)) {
    let target = match[1].trim();
    if (target.startsWith('<') && target.endsWith('>')) target = target.slice(1, -1);
    if (/^(?:[a-z]+:|#)/i.test(target)) continue;
    const hash = target.indexOf('#');
    const relative = hash === -1 ? target : target.slice(0, hash);
    const anchor = hash === -1 ? '' : target.slice(hash + 1);
    const resolved = path.resolve(root, relative);
    if (!fs.existsSync(resolved)) {
      fail(`AGENTS.md: broken documentation route ${target}`);
      continue;
    }
    if (anchor && resolved.endsWith('.md')) {
      const anchors = markdownAnchors(read(resolved));
      if (!anchors.has(decodeURIComponent(anchor).toLowerCase())) {
        fail(`AGENTS.md: broken anchor ${target}`);
      }
    }
  }
}

if (errors.length > 0) {
  for (const error of errors) console.error(`[agent-docs] ${error}`);
  process.exit(1);
}
console.log('[agent-docs] PASS');
