// SPDX-License-Identifier: MIT
// Compare the historical 7.3 configuration contracts with the exact inverse
// of the new upstream options. The installed config is never rewritten.
import fs from 'node:fs';
import assert from 'node:assert/strict';
const rows=fs.readFileSync(new URL('./reference.mjs',import.meta.url),'utf8').split('\n')
    .filter(line=>line.startsWith('        ["CONFIG_')).map(line=>JSON.parse(line.trim().slice(0,-1)));
assert.equal(rows.length,66);
const retained=new Set(['CONFIG_ARM64_ERRATUM_2738461','CONFIG_ARM64_WORKAROUND_BROKEN_AMU_CORECNT',
    'CONFIG_BATTERY_QCOM_BATTMGR_UKE_MIFC_BROKER','CONFIG_V4L2_ISP']);
const delta=rows.filter(([name])=>!retained.has(name));
assert.equal(delta.length,62);
const names=new Set(delta.map(row=>row[0]));
assert.equal(names.size,delta.length);
function key(line){return line.match(/^(?:# )?(CONFIG_[A-Z0-9_]+)(?:=| is not set$)/)?.[1]}
function parse(lines){
    const map=new Map();
    for(const line of lines){
        const name=key(line);
        if(!name)continue;
        assert(!map.has(name),'Repeated '+name);
        if(line.startsWith('CONFIG_'))map.set(name,line.slice(name.length+1));
    }
    assert(map.size>1000);
    return map;
}
for(const path of process.argv.slice(2)){
    assert(path.endsWith('/.config'));
    const lines=fs.readFileSync(path,'utf8').trimEnd().split('\n');
    const original=parse(lines);
    const projected=lines.filter(line=>!names.has(key(line)));
    for(const [name,old,value] of delta){
        assert.equal(original.get(name)??'n',value,'Unexpected Linux 7.4 value for '+name);
        if (old!=='n')projected.push(name+'='+old);
    }
    const inverse=parse(projected);
    for(const [name,old,value] of delta){
        assert.equal(inverse.get(name)??'n',old,name);
        if(value==='n')inverse.delete(name);else inverse.set(name,value);
    }
    assert.deepEqual(inverse,original);
    fs.writeFileSync(path+'.linux740',lines.join('\n')+'\n',{flag:'wx'});
    fs.writeFileSync(path,projected.join('\n')+'\n');
    console.log('Verified 62 upstream 7.4 changes and inverse',path);
}
