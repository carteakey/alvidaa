'use strict';
const assert = require('node:assert/strict');
const {test} = require('node:test');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const script = new vm.Script(fs.readFileSync(path.join(__dirname, '../tools/launch-device-home.cjs'), 'utf8'));

function query(operation, boot, previousResult) {
    const stage = '/var/local/arcglass-device-home-' + 'a'.repeat(24);
    const files = new Map([
        ['session.json', {boot: 'previous'}],
        ['state.private.json', {front: 'other', paired: true}]
    ]);
    if (previousResult) files.set('result.private.json', previousResult);
    const writes = [];
    const fakeFs = {
        constants: fs.constants,
        openSync: name => name,
        closeSync() {},
        existsSync: name => files.has(name),
        fstatSync: name => name === stage
            ? {uid:0, gid:0, mode:0o755, dev:1, ino:2}
            : {uid:0, mode:0o600, size:128, isFile:()=>true},
        readFileSync: name => name === '/proc/sys/kernel/random/boot_id' ? boot : JSON.stringify(files.get(name)),
        writeFileSync: name => writes.push(name)
    };
    let reply;
    script.runInNewContext({
        process: {argv:['node', operation, stage, '1-2', 'use'], chdir() {}},
        require: name => name === 'fs' ? fakeFs : require(name),
        console: {log: text => { reply = JSON.parse(text); }}
    });
    return {reply, writes};
}

test('a prior-boot receipt cannot report live pairing or accept a stop marker', () => {
    for (const op of ['status', 'stop']) {
        const {reply, writes} = query(op, 'new');
        assert.equal(reply.previousBoot, true);
        assert.equal(reply.state, null);
        assert.equal(reply.result.mappingRestored, null);
        assert.deepEqual(writes, []);
    }
});

test('completed historical results and current-boot stop behavior are preserved', () => {
    const saved = {reason:'finished earlier', mappingRestored:true};
    assert.deepEqual(query('status', 'new', saved).reply.result, saved);
    assert.deepEqual(query('status', 'previous').reply, {state:{front:'other', paired:true}, result:null});
    assert.deepEqual(query('stop', 'previous').writes, ['STOP']);
});
