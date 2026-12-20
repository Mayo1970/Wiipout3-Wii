// Builds the data converter: one HTML file that also works from disk, where a page cannot load other files.
// Usage: node tools/make_converter.mjs. Needs npm and tar. Output: build/converter/index.html.
import {execFileSync, execSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {existsSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {fileURLToPath} from 'node:url';

const root = fileURLToPath(new URL('..', import.meta.url));
const deps = join(root, 'build/converter-deps'), out = join(root, 'build/converter');
// The same release as src/web/build.mk.
const archive = 'libflacjs-5.6.0.tgz';
const archiveHash = '0657428606da333c5f48a6a3e95ef56cbcaba2e75ef09b2b963d27500befc8d8';

mkdirSync(deps, {recursive: true});
mkdirSync(out, {recursive: true});
if (!existsSync(join(deps, archive))) execSync('npm pack --silent libflacjs@5.6.0', {cwd: deps});
if (createHash('sha256').update(readFileSync(join(deps, archive))).digest('hex') !== archiveHash)
    throw new Error(`${archive}: wrong SHA-256`);
execFileSync('tar', ['-xzf', archive], {cwd: deps});

const source = path => readFileSync(join(root, path), 'utf8').replace(/\r\n/g, '\n');
const flac = path => readFileSync(join(deps, 'package', path));

const names = `const discTrackNames = [\n${source('src/disc_track_names.inc')}];\n`;
const image = source('src/web/disc-image.js').replace(/^import .*\n/gm, '').replace(/^export /gm, '');
const wasm = `data:application/octet-stream;base64,${flac('dist/libflac.min.wasm.wasm').toString('base64')}`;
const worker = [
    `self.FLAC_SCRIPT_LOCATION = {'libflac.min.wasm.wasm': '${wasm}'};`,
    flac('dist/libflac.min.wasm.js').toString('utf8'),
    names, image, `const knownDisc = ${source('tools/data_converter/checksums.json').trim()};`, source('tools/data_converter/worker.js'),
].join('\n');
const licences = `Wiipout3 and Ship3out\n\n${source('LICENSE')}\n\nlibflac.js\n\n${flac('LICENSE').toString('utf8')}`;

// "<" is escaped so that no text inside can end the page's script element.
const literal = value => JSON.stringify(value).replace(/</g, '\\u003c');
let page = source('tools/data_converter/page.html');
for (const [mark, value] of [['/*WORKER*/""', worker], ['/*LICENCES*/""', licences]]) {
    if (!page.includes(mark)) throw new Error(`page.html: ${mark} not found`);
    page = page.replace(mark, () => literal(value));
}
writeFileSync(join(out, 'index.html'), page);
console.log(join(out, 'index.html'));
