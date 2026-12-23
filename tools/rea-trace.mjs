// Loaded into REA with `node --import`: writes every module file it loads to the path in LUDORIS_REA_TRACE.
import { registerHooks } from 'node:module';
import fs from 'node:fs';
const seen = new Set();
registerHooks({ load(url, context, next) { if (url.startsWith('file:')) seen.add(url); return next(url, context); } });
process.on('exit', () => fs.writeFileSync(process.env.LUDORIS_REA_TRACE, [...seen].join('\n')));
