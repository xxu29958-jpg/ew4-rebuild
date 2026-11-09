"use strict";

if (Process.arch !== "x64") throw new Error("This probe is pinned to the reference x86_64 binary");
const game = Process.getModuleByName("libeuropean-war-4.so");
const gameEnd = game.base.add(game.size);
let activeLabel = null;
let counts = new Map();
let sequence = 0;
let traceBudget = 0;

function inGame(address) {
    return address.compare(game.base) >= 0 && address.compare(gameEnd) < 0;
}

function location(address) {
    const module = Process.findModuleByAddress(address);
    if (!module) return address.toString();
    return module.name + "+" + address.sub(module.base).toString();
}

function emit(event) {
    send({sequence: sequence++, phase: activeLabel, timeMs: Date.now(), ...event});
}

function observe(address, label, detailed) {
    Interceptor.attach(address, {
        onEnter(args) {
            if (activeLabel === null) return;
            counts.set(label, (counts.get(label) || 0) + 1);
            if (detailed && traceBudget > 0) {
                traceBudget--;
                emit({kind: "call", offset: label, thread: this.threadId,
                      args: [args[0], args[1], args[2], args[3]].map(v => v.toString()),
                      caller: location(this.returnAddress)});
            }
        }
    });
}

for (const offset of OBSERVER_OFFSETS) {
    observe(game.base.add(offset), "0x" + offset.toString(16), false);
}
for (const offset of [0x9f060, 0x9fcc0, 0x9fe40, 0xa05e0]) {
    observe(game.base.add(offset), "0x" + offset.toString(16), true);
}
for (const name of ["Java_com_easytech_BaseUtils_ecRenderer_nativeRender",
                    "Java_com_easytech_BaseUtils_ecRenderer_nativeTouch"]) {
    observe(game.getExportByName(name), name, false);
}

const libc = Process.getModuleByName("libc.so");
const combatState = game.base.add(0x22c880);
for (const [offset, name] of [[0xf4540,"seed"], [0xf4550,"get-seed"],
                              [0xf4560,"next"], [0xf4590,"modulo"], [0xf45d0,"range"]]) {
    Interceptor.attach(game.base.add(offset), {
        onEnter(args) {
            this.record = activeLabel !== null;
            if (!this.record) return;
            this.before = combatState.readU64().toString(16);
            this.arguments = [args[0].toInt32(), args[1].toInt32()];
            this.caller = location(this.returnAddress);
        },
        onLeave(result) {
            if (!this.record) return;
            emit({kind: "combat-rng", function: name, before: this.before,
                  after: combatState.readU64().toString(16), args: this.arguments,
                  result: result.toInt32(), caller: this.caller});
        }
    });
}

function unitState(address) {
    if (address.isNull()) return null;
    const definition = address.add(8).readPointer();
    const commander = address.add(0x18).readPointer();
    return {pointer: address.toString(), type: definition.add(8).readS32(),
            category: definition.add(12).readS32(), grade: definition.add(16).readS32(),
            commander: commander.isNull() ? -1 : commander.readS32(),
            strength: address.add(0x20).readS32(), maximum: address.add(0x24).readS32(),
            flags: Array.from(new Uint8Array(address.add(0x28).readByteArray(0x40)))};
}

function resultState(address) {
    return {words: Array.from({length:9}, (_,i) => address.add(0x20+i*4).readS32()),
            flags: Array.from(new Uint8Array(address.add(0x44).readByteArray(8)))};
}

for (const offset of [0x81820,0x80e80,0x81e70,0x51c80,0x51ad0,0x4ddb0]) {
    Interceptor.attach(game.base.add(offset), {
        onEnter(args) {
            this.record = activeLabel !== null;
            if (!this.record) return;
            this.object = args[0];
            this.callId = sequence;
            const record = {kind:"combat-enter", callId:this.callId, offset:"0x"+offset.toString(16),
                            args:[args[0].toString(),args[1].toInt32(),args[2].toInt32()],
                            caller:location(this.returnAddress)};
            if (offset >= 0x80000) record.state = resultState(this.object);
            else if (offset === 0x4ddb0) {
                record.tile = this.object.add(8).readS32();
                record.unit = unitState(this.object.add(0x70).readPointer());
            } else record.unit = unitState(this.object);
            emit(record);
        },
        onLeave(result) {
            if (!this.record) return;
            const record = {kind:"combat-leave", callId:this.callId, offset:"0x"+offset.toString(16),result:result.toInt32()};
            if (offset >= 0x80000) record.state = resultState(this.object);
            else if (offset !== 0x4ddb0) record.unit = unitState(this.object);
            emit(record);
        }
    });
}

for (const name of ["rand", "srand"]) {
    Interceptor.attach(libc.getExportByName(name), {
        onEnter(args) {
            this.record = activeLabel !== null && inGame(this.returnAddress);
            if (!this.record) return;
            this.label = activeLabel;
            this.caller = location(this.returnAddress);
            this.argument = args[0].toInt32();
            this.stack = Thread.backtrace(this.context, Backtracer.ACCURATE).map(location);
        },
        onLeave(result) {
            if (!this.record) return;
            emit({kind: "libc-random", function: name, originalPhase: this.label,
                  caller: this.caller, argument: name === "srand" ? this.argument : null,
                  result: name === "rand" ? result.toInt32() : null, stack: this.stack});
        }
    });
}

rpc.exports = {
    start(label) {
        if (activeLabel !== null) throw new Error("A trace phase is already active");
        counts = new Map();
        traceBudget = 200;
        activeLabel = label;
        emit({kind: "phase-start", combatSeed: combatState.readU64().toString(16)});
        return {phase: label};
    },
    stop() {
        if (activeLabel === null) throw new Error("No active trace phase");
        emit({kind: "call-summary", calls: Object.fromEntries(counts)});
        const result = {phase: activeLabel, uniqueGameCalls: counts.size};
        activeLabel = null;
        return result;
    }
};

send({kind: "ready", architecture: Process.arch, gameBase: game.base.toString(),
      gameSize: game.size, observers: OBSERVER_OFFSETS.length + 6});
