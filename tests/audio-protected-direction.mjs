// SPDX-License-Identifier: GPL-2.0-only
// Compare a single property of the protected graph 40 subgraphs.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';

function normalize(file, token, expected) {
    const blob = readFileSync(file);
    const word = offset => blob.readUInt32LE(offset);
    const counts = new Map();

    for (let offset = 0; offset < blob.length;) {
        assert.ok(offset + 36 <= blob.length);
        assert.equal(word(offset), 0x41536f43); // SND_SOC_TPLG_MAGIC
        assert.equal(word(offset + 16), 36);
        const end = offset + 36 + word(offset + 24);
        assert.ok(end <= blob.length);
        if (word(offset + 12) === 5) { // SND_SOC_TPLG_TYPE_DAPM_WIDGET
            for (let start = offset + 36; start + 52 <= end; start += 4) {
                // Subgraph metadata is a five-entry vendor WORD tuple array.
                if (word(start) !== 52 || word(start + 4) !== 4 || word(start + 8) !== 5)
                    continue;
                const tokens = new Map();
                for (let entry = start + 12; entry < start + 52; entry += 8)
                    tokens.set(word(entry), entry + 4);
                if (![1, 2, 3, 4, 5].every(token => tokens.has(token)))
                    continue;
                const group = word(tokens.get(2));
                if (!expected.has(group))
                    continue;
                assert.equal(word(tokens.get(1)), 40, `Subgraph ${group} belongs to backend 40`);
                assert.equal(word(tokens.get(token)), expected.get(group), `Property ${token} of subgraph ${group}`);
                counts.set(group, (counts.get(group) ?? 0) + 1);
                blob.writeUInt32LE(0, tokens.get(token));
            }
        }
        offset = end;
    }
    assert.equal(counts.get(0x4012), 4, 'Four speaker copies must be present');
    assert.equal(counts.get(0x4013), 2, 'Two VI copies must be present');
    return blob;
}

const [before, after, property = 'direction'] = process.argv.slice(2);
assert.ok(before && after);
assert.ok(['direction', 'scenario'].includes(property), `Unknown subgraph property ${property}`);
const isDirection = property === 'direction';
const token = isDirection ? 4 : 5;
const oldTopology = normalize(before, token, new Map([[0x4012, 1], [0x4013, isDirection ? 2 : 1]]));
const correctedTopology = normalize(after, token, new Map([
    [0x4012, isDirection ? 2 : 0xffffffff],
    [0x4013, isDirection ? 1 : 0xffffffff],
]));
assert.ok(oldTopology.equals(correctedTopology), `Only protected backend ${property} words may differ`);
console.log(isDirection
    ? 'Compiled topology: graph 40 speaker RX=2 and VI TX=1, all other bytes identical.'
    : 'Compiled topology: graph 40 speaker and VI use DONT_CARE; all other bytes match.');
