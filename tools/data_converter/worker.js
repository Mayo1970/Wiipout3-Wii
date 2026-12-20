/* Runs after libFLAC and src/web/disc-image.js in one worker script; tools/make_converter.mjs joins them.
 * Extracts the disc once and packs the result twice: as an .evil file and as a ZIP. */
const EVIL_VERSION = 1, EVIL_HEADER = 16, EVIL_ENTRY = 208, EVIL_PATH = 200;
// One FAT cluster on most cards, so each file keeps the sector alignment that a separate file has.
const EVIL_ALIGN = 32768;

const crcTable = new Uint32Array(256);
for (let n = 0; n < 256; ++n) {
    let c = n;
    for (let k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    crcTable[n] = c;
}

function crcUpdate(crc, bytes) {
    for (let i = 0; i < bytes.length; ++i) crc = crcTable[(crc ^ bytes[i]) & 0xff] ^ (crc >>> 8);
    return crc;
}

// The browser can keep a Blob on disk, so the whole disc does not stay in memory.
async function collect(path, content) {
    const chunks = [];
    let crc = 0xffffffff;
    if (content[Symbol.asyncIterator]) {
        for await (const chunk of content) {
            crc = crcUpdate(crc, chunk);
            chunks.push(chunk);
        }
    } else {
        crc = crcUpdate(crc, content);
        chunks.push(content);
    }
    return {path: encoder.encode(path), blob: new Blob(chunks), crc: ~crc >>> 0};
}

// src/wii/evil.c reads this layout. Big-endian: "EVIL", version, entry count, file size; then offset, size, path.
function packEvil(entries) {
    const index = new Uint8Array(EVIL_HEADER + entries.length * EVIL_ENTRY), view = new DataView(index.buffer);
    const parts = [index];
    let at = index.length;
    entries.forEach(({path, blob}, i) => {
        if (path.length >= EVIL_PATH) throw new Error(`Path too long: ${text.decode(path)}`);
        const gap = (EVIL_ALIGN - at % EVIL_ALIGN) % EVIL_ALIGN, record = EVIL_HEADER + i * EVIL_ENTRY;
        at += gap;
        view.setUint32(record, at);
        view.setUint32(record + 4, blob.size);
        index.set(path, record + 8);
        parts.push(new Uint8Array(gap), blob);
        at += blob.size;
    });
    index.set(encoder.encode('EVIL'));
    view.setUint32(4, EVIL_VERSION);
    view.setUint32(8, entries.length);
    view.setUint32(12, at);
    return new Blob(parts, {type: 'application/octet-stream'});
}

function packZip(entries) {
    const UTF8_NAMES = 0x800, now = new Date();
    const time = now.getHours() << 11 | now.getMinutes() << 5 | now.getSeconds() >> 1;
    const date = now.getFullYear() - 1980 << 9 | now.getMonth() + 1 << 5 | now.getDate();
    const parts = [], central = [];
    let at = 0, centralSize = 0;
    for (const {path, blob, crc} of entries) {
        const name = new Uint8Array(7 + path.length);
        name.set(encoder.encode('assets/'));
        name.set(path, 7);
        const local = new DataView(new ArrayBuffer(30)), record = new DataView(new ArrayBuffer(46));
        local.setUint32(0, 0x04034b50, true);
        record.setUint32(0, 0x02014b50, true);
        record.setUint16(4, 20, true);
        // Both headers hold the same fields from here; the central one starts two bytes later.
        for (const [view, base] of [[local, 4], [record, 6]]) {
            view.setUint16(base, 20, true);
            view.setUint16(base + 2, UTF8_NAMES, true);
            view.setUint16(base + 6, time, true);
            view.setUint16(base + 8, date, true);
            view.setUint32(base + 10, crc, true);
            view.setUint32(base + 14, blob.size, true);
            view.setUint32(base + 18, blob.size, true);
            view.setUint16(base + 22, name.length, true);
        }
        record.setUint32(42, at, true);
        parts.push(local, name, blob);
        central.push(record, name);
        at += 30 + name.length + blob.size;
        centralSize += 46 + name.length;
    }
    const end = new DataView(new ArrayBuffer(22));
    end.setUint32(0, 0x06054b50, true);
    end.setUint16(8, entries.length, true);
    end.setUint16(10, entries.length, true);
    end.setUint32(12, centralSize, true);
    end.setUint32(16, at, true);
    return new Blob([...parts, ...central, end], {type: 'application/zip'});
}

// knownDisc is checksums.json, made from a disc image whose tracks all match Redump. The music is checked as raw
// CD audio, because the track names in a CUE change the FLAC files.
function discMatches(entries, musicCrc) {
    const hex = crc => (crc >>> 0).toString(16).padStart(8, '0');
    const found = new Map(entries.map(({path, crc}) => [text.decode(path), hex(crc)]));
    return Object.entries(knownDisc.files).every(([path, crc]) => found.get(`files/${path}`) === crc) &&
        Object.entries(knownDisc.music).every(([track, crc]) => musicCrc.has(+track) && hex(~musicCrc.get(+track)) === crc);
}

const flacReady = new Promise(resolve => {
    if (Flac.isReady()) resolve(Flac);
    else Flac.onready = () => resolve(Flac);
});

async function convert(selected) {
    const cues = selected.filter(file => /\.cue$/i.test(file.name));
    if (cues.length !== 1) throw new Error('Select one .cue file together with all of its .bin files.');
    const image = await cueImage(cues[0], new Map(selected.map(file => [file.name.toLowerCase(), file])));
    if (image.missing)
        throw new Error(`The .cue file needs these files too. Select all of them at once:\n${image.missing.join('\n')}`);
    if (image.tracks.length < 2)
        throw new Error('This image has no CD music. Use a complete .cue and .bin image of the disc.');

    const total = image.tracks.reduce((sum, track) => sum + track.count, 0), read = image.read;
    const musicCrc = new Map();
    let done = 0;
    image.read = async (track, frame, count) => {
        const bytes = await read(track, frame, count);
        if (track.mode === 'AUDIO')
            musicCrc.set(track.number, crcUpdate(musicCrc.get(track.number) ?? 0xffffffff, bytes));
        done += count;
        postMessage({progress: Math.min(done / total, 1)});
        return bytes;
    };
    const entries = [];
    const result = await extractImage(image, async (path, content) => { entries.push(await collect(path, content)); },
        () => flacReady, line => postMessage({line}));
    postMessage({done: result, matches: discMatches(entries, musicCrc), evil: packEvil(entries), zip: packZip(entries)});
}

onmessage = ({data}) => convert(data).catch(error => postMessage({error: error.message || String(error)}));
