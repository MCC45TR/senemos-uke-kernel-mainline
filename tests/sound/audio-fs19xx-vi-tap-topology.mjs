// SPDX-License-Identifier: GPL-2.0-only
// Offline trial. The running FS19xx driver does not admit the diagnostic graph.
import assert from 'node:assert/strict';
import { readFileSync, writeFileSync } from 'node:fs';

const SOURCE = 0x4960;
const SPLITTER = 0x4763;
const PROTECTION = 0x49fd;
const READ_ENDPOINT = 0x6f00;
const FEEDBACK_SUBGRAPH = 0x4013;
const CAPTURE_SUBGRAPH = 0x4014;
const BACKEND = 40;
const token = {
    backend: 1, group: 2, direction: 4, scenario: 5,
    container: 100, domain: 104,
    module: 200, instance: 201, inputs: 202, outputs: 203, output: 206,
    input: 207, source: 208, destination: 209, output2: 210, input2: 211,
    destination2: 212, lanes: 272,
};

function replaceOne(text, before, after) {
    assert.equal(text.split(before).length, 2, `Expected one ${before}`);
    return text.replace(before, () => after);
}

function emitTuple(name, values) {
    const fields = Object.entries(values).map(([key, value]) => `        ${key} "${value}"`);
    return `SectionVendorTuples."${name}" {
    tokens "audioreach_tokens"
    tuples."word.u32_data" {
${fields.join('\n')}
    }
}
SectionData."${name}" { tuples "${name}" }
`;
}

function emitModule(name, type, group, container, instance, module, inputs, outputs, routes) {
    const links = Object.fromEntries(routes.flatMap(([output, destination, input], index) => {
        const suffix = index || '';
        return [[`AR_TKN_U32_MODULE_SRC_OP_PORT_ID${suffix}`, output],
            [`AR_TKN_U32_MODULE_DST_INSTANCE_ID${suffix}`, destination],
            [`AR_TKN_U32_MODULE_DST_IN_PORT_ID${suffix}`, input]];
    }));
    return emitTuple(name, {
        AR_TKN_U32_MODULE_ID: module, AR_TKN_U32_MODULE_INSTANCE_ID: instance,
        AR_TKN_U32_MODULE_MAX_IP_PORTS: inputs, AR_TKN_U32_MODULE_MAX_OP_PORTS: outputs,
        AR_TKN_U32_MODULE_SRC_INSTANCE_ID: instance, ...links,
    }) + `SectionWidget."${name}" {
    index "${BACKEND}"
    type "${type}"
    no_pm "true"
    subseq "10"
    data [ "${group}" "${container}" "${name}" ]
}
`;
}

function generate(base) {
    for (const id of [SPLITTER, READ_ENDPOINT, CAPTURE_SUBGRAPH, 0x5014]) {
        assert(!new RegExp(`"(?:0x${id.toString(16)}|${id})"`, 'i').test(base), 'Trial ID already present');
    }
    const declarations = '    AR_TKN_U32_MODULE_DST_INSTANCE_ID "209"';
    base = replaceOne(base, declarations, `${declarations}
    AR_TKN_U32_MODULE_SRC_OP_PORT_ID1 "210"
    AR_TKN_U32_MODULE_DST_IN_PORT_ID1 "211"
    AR_TKN_U32_MODULE_DST_INSTANCE_ID1 "212"`);
    base = replaceOne(base, '        AR_TKN_U32_MODULE_DST_INSTANCE_ID "0x49fd"',
        `        AR_TKN_U32_MODULE_DST_INSTANCE_ID "${SPLITTER}"`);
    base = replaceOne(base, '        "spk.fs.tx, , spk.vi.source"',
        '        "spk.vi.split, , spk.vi.source"\n        "spk.fs.tx, , spk.vi.split"\n        "spk.vi.read, , spk.vi.split"');
    return base + '\n# Offline trial: separate read subgraph without an ALSA PCM link.\n'
        + emitTuple('vi_capture_sg', {
            AR_TKN_DAI_INDEX: BACKEND, AR_TKN_U32_SUB_GRAPH_INSTANCE_ID: CAPTURE_SUBGRAPH,
            AR_TKN_U32_SUB_GRAPH_PERF_MODE: 2, AR_TKN_U32_SUB_GRAPH_DIRECTION: 1,
            AR_TKN_U32_SUB_GRAPH_SCENARIO_ID: '0xffffffff',
        }) + emitTuple('vi_capture_container', {
            AR_TKN_U32_CONAINER_INSTANCE_ID: 0x5014, AR_TKN_U32_CONAINER_CAPABILITY_ID: '0x0b001001',
            AR_TKN_U32_CONAINER_STACK_SIZE: 8192, AR_TKN_U32_CONAINER_GRAPH_POS: 4,
            AR_TKN_U32_CONAINER_PROC_DOMAIN: 2,
        }) + emitModule('spk.vi.split', 'src', 'vi_device_sg', 'vi_device_container',
            SPLITTER, 0x07001011, 1, 2, [[1, PROTECTION, 2], [3, READ_ENDPOINT, 2]])
        + emitModule('spk.vi.read', 'aif_out', 'vi_capture_sg', 'vi_capture_container',
            READ_ENDPOINT, 0x07001001, 1, 0, []);
}

// Compare the ALSA topology vendor arrays, including the existing RX/TX control link.
function readTopology(blob) {
    const word = offset => blob.readUInt32LE(offset);
    const widgets = new Map();
    const pcmBlocks = [];
    for (let offset = 0; offset < blob.length;) {
        assert.equal(word(offset), 0x41536f43);
        const kind = word(offset + 12);
        assert.equal(word(offset + 16), 36);
        const start = offset + 36;
        const end = start + word(offset + 24);
        assert(end <= blob.length);
        if (kind === 7) pcmBlocks.push(blob.subarray(offset, end));
        if (kind === 5) {
            for (let pos = start; pos + 132 <= end; pos += 4) {
                if (word(pos) !== 132 || word(pos + 124) !== 0) continue;
                const nul = blob.indexOf(0, pos + 8);
                if (nul < 0 || nul >= pos + 52) continue;
                const name = blob.toString('ascii', pos + 8, nul);
                if (!name.startsWith('spk.') && !name.startsWith('mic.')) continue;
                const words = new Map();
                const payloadEnd = pos + 132 + word(pos + 128);
                assert(payloadEnd <= end);
                for (let array = pos + 132; array < payloadEnd;) {
                    const arrayEnd = array + word(array);
                    assert(arrayEnd > array && arrayEnd <= payloadEnd);
                    if (word(array + 4) === 4 || word(array + 4) === 5) {
                        assert.equal(arrayEnd, array + 12 + 8 * word(array + 8));
                        for (let entry = array + 12; entry < arrayEnd; entry += 8) {
                            assert(!words.has(word(entry)));
                            words.set(word(entry), word(entry + 4));
                        }
                    }
                    array = arrayEnd;
                }
                if (!words.has(token.instance)) continue;
                assert(!widgets.has(name));
                widgets.set(name, words);
            }
        }
        offset = end;
    }
    return { widgets, pcmBlocks };
}

function check(before, after) {
    assert.deepEqual(before.pcmBlocks, after.pcmBlocks, 'Existing ALSA PCMs must be identical');
    assert.equal(after.widgets.size, before.widgets.size + 2);
    for (const [name, baseline] of before.widgets) {
        const expected = new Map(baseline);
        if (name === 'spk.vi.source') expected.set(token.destination, SPLITTER);
        assert.deepEqual(after.widgets.get(name), expected, name);
    }
    const requireFields = (name, fields) => {
        const widget = after.widgets.get(name);
        assert(widget, name);
        for (const [field, value] of Object.entries(fields)) assert.equal(widget.get(token[field]), value, `${name} ${field}`);
    };
    requireFields('spk.vi.source', { backend: BACKEND, group: FEEDBACK_SUBGRAPH,
        instance: SOURCE, output: 1, destination: SPLITTER, input: 2, lanes: 1 });
    requireFields('spk.vi.split', { backend: BACKEND, group: FEEDBACK_SUBGRAPH,
        instance: SPLITTER, module: 0x07001011, inputs: 1, outputs: 2,
        output: 1, input: 2, destination: PROTECTION, output2: 3, input2: 2, destination2: READ_ENDPOINT });
    requireFields('spk.vi.read', { backend: BACKEND, group: CAPTURE_SUBGRAPH,
        instance: READ_ENDPOINT, module: 0x07001001, inputs: 1, outputs: 0, direction: 1, domain: 2 });
    console.log('Compiled topology preserves speaker protection and microphone tuples, with independent VI read subgraph.');
}

const [mode, input, output] = process.argv.slice(2);
if (mode === 'generate') writeFileSync(output, generate(readFileSync(input, 'utf8')), { flag: 'wx' });
else if (mode === 'verify') check(readTopology(readFileSync(input)), readTopology(readFileSync(output)));
else throw new Error('Use generate or verify with two file paths');
