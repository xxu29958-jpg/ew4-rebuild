
let calculationDepth = 0;
let calculationNumber = 0;
function richUnit(unit) {
    const result = unitState(unit);
    const definition = unit.add(8).readPointer();
    const commander = unit.add(0x18).readPointer();
    result.definitionWordsFrom8 = Array.from({length:12}, (_,i) => definition.add(8+i*4).readS32());
    result.moraleWord = unit.add(0x44).readS32();
    result.veteranWord = unit.add(0x34).readS32();
    result.cooldownWord = unit.add(0x60).readS32();
    if (!commander.isNull()) {
        result.commanderAbilities = Array.from({length:7}, (_,i) => commander.add(0x20+i*4).readS32());
        result.commanderSkillCount = commander.add(0x40).readS32();
        result.items = [commander.add(0x44).readS32(), commander.add(0x48).readS32()];
    }
    return result;
}

function tileInputs(tile) {
    const country = tile.add(0x68).readPointer();
    return {tile:tile.add(8).readS32(), terrainByte:tile.add(0x1c).readU8(),
            overlayWord:tile.add(0x3c).readS32(), hasConstruction:!tile.add(0x40).readPointer().isNull(),
            hasOverlayObject:!tile.add(0x48).readPointer().isNull(),
            owner:country.isNull()?null:country.readS32(),
            countryAiFlag:country.isNull()?null:country.add(0x54).readU8(),
            countryDefenseFloat:country.isNull()?null:country.add(0x28).readFloat()};
}

Interceptor.attach(game.base.add(0x80e80), {
    onEnter(args) { this.record = activeLabel !== null; if (this.record) {
        calculationDepth++;
        calculationNumber++;
        emit({kind:"calculation-start", number:calculationNumber, attackerTile:args[1].toInt32(),defenderTile:args[2].toInt32(),rngState:combatState.readU64().toString(16)});
    } },
    onLeave(result) { if (this.record) calculationDepth--; }
});

Interceptor.attach(game.base.add(0x85700), {
    onEnter(args) {
        this.record = activeLabel !== null && calculationDepth > 0;
        if (this.record) this.tile = args[1].toInt32();
    },
    onLeave(result) {
        if (!this.record || result.isNull()) return;
        const unit = result.add(0x70).readPointer();
        emit({kind:"calculation-tile-input", number:calculationNumber, requestedTile:this.tile,
              tile:tileInputs(result),unit:unit.isNull()?null:richUnit(unit)});
    }
});

for (const offset of [0x52660,0x52680,0x55cf0,0x55d70,0x4e5a0,0x4e660,0x6bc00,0x55950,0x55600]) {
    Interceptor.attach(game.base.add(offset), {
        onEnter(args) {
            this.record = activeLabel !== null && calculationDepth > 0;
            if (!this.record) return;
            this.argument = args[1].toInt32();
            this.caller = location(this.returnAddress);
        },
        onLeave(result) {
            if (!this.record) return;
            let value = result.toInt32();
            if (offset === 0x55950) value &= 255;
            const event = {kind:"damage-input-helper", offset:"0x"+offset.toString(16), argument:this.argument, result:value,caller:this.caller};
            if (offset === 0x6bc00) event.tableRow = Array.from({length:4},(_,i)=>result.add(i*4).readS32());
            emit(event);
        }
    });
}
