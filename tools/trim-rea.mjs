// Works out which files of the REA package Ludoris needs, by running both commands Ludoris uses over success and failure
// cases and recording every file loaded. Writes third_party/rea/files.txt ("<sha256>  <path>"). Run via trim-rea.ps1.
import { spawn } from 'node:child_process';
import { createHash, randomBytes } from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const tools = path.dirname(fileURLToPath(import.meta.url));
const repo = path.dirname(tools);
const pkg = path.join(repo, 'external', 'rea-full', 'package');
const fixtures = path.join(repo, 'out', 'fixtures', 'unity');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'ludoris-trim-'));
const managed = path.join(fixtures, 'Mono2x', 'LudorisUnityFixture_Data', 'Managed');
const code = path.join(managed, 'Assembly-CSharp.dll');
const corlib = path.join(managed, 'mscorlib.dll');
const metadata = path.join(fixtures, 'IL2CPP', 'LudorisUnityFixture_Data', 'il2cpp_data', 'Metadata', 'global-metadata.dat');
const binary = path.join(fixtures, 'IL2CPP', 'GameAssembly.dll');
for (const needed of [pkg, code, corlib, metadata, binary]) {
  if (!fs.existsSync(needed)) throw new Error(`missing: ${needed} (run tools\\bootstrap-rea.ps1 and tools\\build-unity-fixture.ps1)`);
}

const write = (name, bytes) => { const p = path.join(work, name); fs.writeFileSync(p, bytes); return p; };
const random = write('random.dat', randomBytes(4096));
// Metadata headers of every version REA accepts, followed by nothing usable.
const headers = [24, 27, 29, 31, 39, 99].map((version) => {
  const bytes = Buffer.alloc(512);
  bytes.writeUInt32LE(0xfab11baf, 0);
  bytes.writeInt32LE(version, 4);
  return write(`v${version}.dat`, bytes);
});

const common = ['--detail', 'complete', '--json', '--no-retain'];
const members = (file, ...more) => ['inspect-managed-members', file, '--max-metadata-representation-bytes', '4294967296', ...more, ...common];
const il2cpp = (file, ...more) => ['inspect-il2cpp-metadata', file, ...more, ...common];
const filter = ['--filter-output', 'subject,operation,evidence_format,normalized_result.coverage,normalized_result.types,normalized_result.call_edges'];
const withMethods = ['--filter-output', 'subject,operation,evidence_format,normalized_result.coverage,normalized_result.types,normalized_result.methods'];
const cases = [
  members(code, ...filter),
  members(corlib, ...filter),
  members(corlib, '--type', 'System.Threading.Monitor', ...withMethods),
  ['inspect-managed-members', corlib, ...common],
  members(binary, ...filter),
  members(random, ...filter),
  members(path.join(work, 'absent.dll'), ...filter),
  il2cpp(metadata, '--binary', binary),
  il2cpp(metadata),
  il2cpp(metadata, '--binary', code),
  il2cpp(metadata, '--binary', path.join(work, 'absent.dll')),
  il2cpp(random),
  ...headers.map((h) => il2cpp(h)),
];

const env = { SystemRoot: process.env.SystemRoot, NO_UPDATE_NOTIFIER: '1', TEMP: work, TMP: work, HOME: work, USERPROFILE: work, APPDATA: work, LOCALAPPDATA: work };
const hook = pathToFileURL(path.join(tools, 'rea-trace.mjs')).href;
const traces = [];
let next = 0;
async function runner() {
  while (next < cases.length) {
    const index = next++;
    const trace = path.join(work, `trace-${index}.txt`);
    traces.push(trace);
    await new Promise((resolve, reject) => {
      const child = spawn(process.execPath, ['--max-old-space-size=4096', '--import', hook, path.join(pkg, 'scripts', 'rea.mjs'), ...cases[index]],
        { env: { ...env, LUDORIS_REA_TRACE: trace }, stdio: 'ignore' });
      child.on('error', reject);
      child.on('exit', (status) => { console.log(`case ${index} ${cases[index][0]} exit ${status}`); resolve(); });
    });
  }
}
await Promise.all([runner(), runner(), runner(), runner()]);

const inside = (p) => p.toLowerCase().startsWith(pkg.toLowerCase() + path.sep);
const keep = new Set();
for (const trace of traces) {
  for (const url of fs.readFileSync(trace, 'utf8').split('\n')) {
    if (!url) continue;
    const file = path.normalize(fileURLToPath(url.split('?')[0]));
    if (inside(file)) keep.add(file);
  }
}
// The launcher checks that these exist but does not load all of them.
for (const name of ['cli.js', 'cliOneShot.js', 'cliResultOutput.js', 'cliBuiltinArguments.js']) keep.add(path.join(pkg, 'dist', 'cli-runtime', name));
const notice = /^(licen[cs]e|notice|copying|third_party)/i;
for (const file of [...keep]) {
  for (let dir = path.dirname(file); dir.length >= pkg.length; dir = path.dirname(dir)) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
      if (entry.isFile() && (entry.name === 'package.json' || notice.test(entry.name))) keep.add(path.join(dir, entry.name));
    }
  }
}
const walk = (dir) => fs.readdirSync(dir, { withFileTypes: true }).flatMap((e) => e.isDirectory() ? walk(path.join(dir, e.name)) : [path.join(dir, e.name)]);
for (const file of walk(path.join(pkg, 'licenses'))) keep.add(file);
keep.add(path.join(pkg, 'DISCLAIMER.md'));

const native = [...keep].filter((f) => /\.(node|dll|exe)$/i.test(f));
if (native.length) throw new Error(`native code would be shipped: ${native.join(', ')}`);
const lines = [...keep]
  .map((f) => `${createHash('sha256').update(fs.readFileSync(f)).digest('hex')}  ${path.relative(pkg, f).split(path.sep).join('/')}`)
  .sort((a, b) => (a.slice(66) < b.slice(66) ? -1 : 1));
fs.writeFileSync(path.join(repo, 'third_party', 'rea', 'files.txt'),
  '# The files of rea-agents that Ludoris ships, with their SHA-256. Made by tools/trim-rea.ps1; do not edit by hand.\n' + lines.join('\n') + '\n');
console.log(`${lines.length} files, ${(lines.reduce((sum, l) => sum + fs.statSync(path.join(pkg, l.slice(66))).size, 0) / 1e6).toFixed(1)} MB`);
fs.rmSync(work, { recursive: true, force: true });
