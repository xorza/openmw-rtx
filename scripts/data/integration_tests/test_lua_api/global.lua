local testing = require('testing_util')
local core = require('openmw.core')
local async = require('openmw.async')
local util = require('openmw.util')
local types = require('openmw.types')
local vfs = require('openmw.vfs')
local world = require('openmw.world')
local calendar = require('openmw_aux.calendar')
local I = require('openmw.interfaces')
local storage = require('openmw.storage')

local function initPlayer(player)
    player = player or world.players[1]
    player:teleport('', util.vector3(4096, 4096, 1745), util.transform.identity)
    coroutine.yield()
    return player
end

testing.setSetupLocalTest(function(player)
    initPlayer(player)
end)

testing.registerGlobalTest('crash in lua coroutine when accessing type (#8757)', function()
    local co = coroutine.wrap(function()
        testing.expectEqual(tostring(world.players[1].type), 'Player')
    end)
    co()
end)

testing.registerGlobalTest('timers', function()
    testing.expectAlmostEqual(core.getGameTimeScale(), 30, 'incorrect getGameTimeScale() result')
    testing.expectAlmostEqual(core.getSimulationTimeScale(), 1, 'incorrect getSimulationTimeScale result')

    local startGameTime = core.getGameTime()
    local startSimulationTime = core.getSimulationTime()

    local ts1, ts2, th1, th2
    local cb = async:registerTimerCallback("tfunc", function(arg)
        if arg == 'g' then
            th1 = core.getGameTime() - startGameTime
        else
            ts1 = core.getSimulationTime() - startSimulationTime
        end
    end)
    async:newGameTimer(36, cb, 'g')
    async:newSimulationTimer(0.5, cb, 's')
    async:newUnsavableGameTimer(72, function()
        th2 = core.getGameTime() - startGameTime
    end)
    async:newUnsavableSimulationTimer(1, function()
        ts2 = core.getSimulationTime() - startSimulationTime
    end)

    while not (ts1 and ts2 and th1 and th2) do
        coroutine.yield()
    end

    testing.expectGreaterOrEqual(th1, 36, 'async:newGameTimer failed')
    testing.expectGreaterOrEqual(ts1, 0.5, 'async:newSimulationTimer failed')
    testing.expectGreaterOrEqual(th2, 72, 'async:newUnsavableGameTimer failed')
    testing.expectGreaterOrEqual(ts2, 1, 'async:newUnsavableSimulationTimer failed')
end)

testing.registerGlobalTest('teleport', function()
    local player = world.players[1]
    player:teleport('', util.vector3(100, 50, 500), util.transform.rotateZ(math.rad(90)))
    coroutine.yield()
    testing.expect(player.cell.isExterior, 'teleport to exterior failed')
    testing.expectEqualWithDelta(player.position.x, 100, 1, 'incorrect position after teleporting')
    testing.expectEqualWithDelta(player.position.y, 50, 1, 'incorrect position after teleporting')
    testing.expectEqualWithDelta(player.position.z, 500, 1, 'incorrect position after teleporting')
    testing.expectEqualWithDelta(player.rotation:getYaw(), math.rad(90), 0.05, 'incorrect yaw rotation after teleporting')
    testing.expectEqualWithDelta(player.rotation:getPitch(), math.rad(0), 0.05, 'incorrect pitch rotation after teleporting')

    local rotationX1, rotationZ1 = player.rotation:getAnglesXZ()
    testing.expectEqualWithDelta(rotationX1, math.rad(0), 0.05, 'incorrect x rotation from getAnglesXZ after teleporting')
    testing.expectEqualWithDelta(rotationZ1, math.rad(90), 0.05, 'incorrect z rotation from getAnglesXZ after teleporting')

    local rotationZ2, rotationY2, rotationX2 = player.rotation:getAnglesZYX()
    testing.expectEqualWithDelta(rotationZ2, math.rad(90), 0.05, 'incorrect z rotation from getAnglesZYX after teleporting')
    testing.expectEqualWithDelta(rotationY2, math.rad(0), 0.05, 'incorrect y rotation from getAnglesZYX after teleporting')
    testing.expectEqualWithDelta(rotationX2, math.rad(0), 0.05, 'incorrect x rotation from getAnglesZYX after teleporting')

    player:teleport('', player.position, {rotation=util.transform.rotateZ(math.rad(-90)), onGround=true})
    coroutine.yield()
    testing.expectEqualWithDelta(player.rotation:getYaw(), math.rad(-90), 0.05, 'options.rotation is not working')
    testing.expectLessOrEqual(player.position.z, 400, 'options.onGround is not working')

    player:teleport('', util.vector3(50, -100, 0))
    coroutine.yield()
    testing.expect(player.cell.isExterior, 'teleport to exterior failed')
    testing.expectEqualWithDelta(player.position.x, 50, 1, 'incorrect position after teleporting')
    testing.expectEqualWithDelta(player.position.y, -100, 1, 'incorrect position after teleporting')
    testing.expectEqualWithDelta(player.rotation:getYaw(), math.rad(-90), 0.05, 'teleporting changes rotation')
end)

-- A pillar under the first interior must not move the second's floor: below that one's lowest
-- collision object the player is put back where `coc` puts them, at the museum door's destination.
testing.registerGlobalTest('void reset in an interior reads that interior alone', function()
    local player = world.players[1]
    player:teleport('Chamber of Initiation', util.vector3(0, 0, 400))
    coroutine.yield()
    local deep = world.createObject('HubTemple_Pillar01')
    deep:teleport('Chamber of Initiation', util.vector3(0, 0, -50000))
    coroutine.yield()

    player:teleport('Museum of Wonders, Stairway', util.vector3(500, 500, -1000))
    coroutine.yield()
    testing.expectEqual(player.cell.name, 'Museum of Wonders, Stairway')
    testing.expectEqualWithDelta(player.position.x, 0, 1, 'the void reset did not fire')
    testing.expectEqualWithDelta(player.position.y, -300, 1, 'the void reset did not fire')

    deep:remove()
    player:teleport('', util.vector3(4096, 4096, 1745))
    coroutine.yield()
end)

-- The player is put back at the museum door's destination once 90 units below the lowest collision
-- object. HubTemple_Pillar01 reaches about 37 units under its origin standing, and about 47 lying down.
testing.registerGlobalTest('void reset follows a collision object after it was added', function()
    local player = world.players[1]
    local museum = 'Museum of Wonders, Stairway'
    local function expectPlayerAt(z, expectedX, expectedY, message)
        player:teleport(museum, util.vector3(500, 500, z))
        coroutine.yield()
        testing.expectEqualWithDelta(player.position.x, expectedX, 1, message)
        testing.expectEqualWithDelta(player.position.y, expectedY, 1, message)
    end
    local function expectReset(z, message)
        expectPlayerAt(z, 0, -300, message)
    end
    local function expectNoReset(z, message)
        expectPlayerAt(z, 500, 500, message)
    end

    expectReset(-1000, 'the floor alone')

    local pillar = world.createObject('HubTemple_Pillar01')
    local function away(z)
        return util.vector3(10000, 10000, z)
    end
    pillar:teleport(museum, away(2000))
    coroutine.yield()
    expectReset(-1000, 'a pillar above the floor')

    pillar:teleport(museum, away(-50000))
    coroutine.yield()
    expectNoReset(-49000, 'a pillar lowered')

    pillar:teleport(museum, away(2000))
    coroutine.yield()
    expectReset(-1000, 'a pillar raised')

    -- Scaled by 100 from its origin at z 0, it reaches z -3700 standing, and z -4700 lying down.
    pillar:teleport(museum, away(0))
    pillar:setScale(100)
    coroutine.yield()
    expectNoReset(-1000, 'a pillar scaled up')
    expectReset(-4300, 'a pillar scaled up, below it')

    pillar:teleport(museum, away(0), { rotation = util.transform.rotateX(math.rad(90)) })
    coroutine.yield()
    expectNoReset(-4300, 'a pillar laid down')

    pillar:teleport(museum, away(0), { rotation = util.transform.identity })
    pillar:setScale(1)
    coroutine.yield()
    expectReset(-1000, 'a pillar scaled down')

    pillar:teleport(museum, away(-50000))
    coroutine.yield()
    expectNoReset(-49000, 'a pillar lowered again')
    pillar:remove()
    coroutine.yield()
    expectReset(-1000, 'a pillar removed')

    player:teleport('', util.vector3(4096, 4096, 1745))
    coroutine.yield()
end)

testing.registerGlobalTest('getGMST', function()
    testing.expectEqual(core.getGMST('non-existed gmst'), nil)
    testing.expectEqual(core.getGMST('Water_RippleFrameCount'), 4)
    testing.expectEqual(core.getGMST('Inventory_DirectionalDiffuseR'), 0.5)
    testing.expectEqual(core.getGMST('Level_Up_Level2'), 'something')
end)

testing.registerGlobalTest('MWScript', function()
    local variableStoreCount = 20
    local variableStore = world.mwscript.getGlobalVariables(player)
    testing.expectEqual(variableStoreCount, #variableStore)

    variableStore.year = 5
    testing.expectEqual(5, variableStore.year)
    variableStore.year = 1
    local indexCheck = 0
    for index, value in ipairs(variableStore) do
        testing.expectEqual(variableStore[index], value)
        indexCheck = indexCheck + 1
    end
    testing.expectEqual(variableStoreCount, indexCheck)
    indexCheck = 0
    for index, value in pairs(variableStore) do
        testing.expectEqual(variableStore[index], value)
        indexCheck = indexCheck + 1
    end
    testing.expectEqual(variableStoreCount, indexCheck)
end)

local function testRecordStore(store, storeName, skipPairs)
    testing.expect(store.records)
    local firstRecord = store.records[1]
    if not firstRecord then
        return
    end
    testing.expectEqual(firstRecord.id, store.records[firstRecord.id].id)
    local status, _ = pcall(function()
        for index, value in ipairs(store.records) do
            if value.id == firstRecord.id then
                testing.expectEqual(index, 1, storeName)
                break
            end
        end
    end)

    testing.expectEqual(status, true, storeName)
end

testing.registerGlobalTest('record stores', function()
    for key, type in pairs(types) do
        if type.records then
            testRecordStore(type, key)
        end
    end
    testRecordStore(core.magic.enchantments, "enchantments")
    testRecordStore(core.magic.effects, "effects", true)
    testRecordStore(core.magic.spells, "spells")

    testRecordStore(core.stats.Attribute, "Attribute")
    testRecordStore(core.stats.Skill, "Skill")

    testRecordStore(core.sound, "sound")
    testRecordStore(core.factions, "factions")
    testRecordStore(core.regions, "regions")
    testRecordStore(core.dialogue.greeting, "dialogue greeting")
    testRecordStore(core.dialogue.topic, "dialogue topic")
    testRecordStore(core.dialogue.journal, "dialogue journal")
    testRecordStore(core.dialogue.persuasion, "dialogue persuasion")
    testRecordStore(core.dialogue.voice, "dialogue voice")

    testRecordStore(types.NPC.classes, "classes")
    testRecordStore(types.NPC.races, "races")
    testRecordStore(types.Player.birthSigns, "birthSigns")
end)

testing.registerGlobalTest('record creation', function()
    local newLight = {
        isCarriable = true,
        isDynamic = true,
        isFire =false,
        isFlicker = false,
        isFlickerSlow = false,
        isNegative = false,
        isOffByDefault = false,
        isPulse = false,
        weight = 1,
        value = 10,
        duration = 12,
        radius = 30,
        color = util.color.hex('123456'),
        name = "TestLight",
        model = "meshes/marker_door.dae"
    }
    local draft = types.Light.createRecordDraft(newLight)
    local record = world.createRecord(draft)
    for key, value in pairs(newLight) do
        testing.expectEqual(record[key], value)
    end
end)

-- `door_solid.nif` and `door_nocollision.nif` are one box, 20 units thick, 600 wide and 400 high, the second flagged
-- `NCO`: actors walk through it. It takes the solid one's place, and the way is open again.
testing.registerGlobalTest('a door without collision bars no path', function()
    local player = initPlayer()
    local function placeDoor(model)
        local record = world.createRecord(types.Door.createRecordDraft({ name = model, model = model }))
        local door = world.createObject(record.id)
        door:teleport('', util.vector3(4096, 4096, 1745))
        return door
    end

    local solid = placeDoor('meshes/door_solid.nif')
    testing.runLocalTest(player, 'a door without collision bars no path - way', true)

    solid:remove()
    local open = placeDoor('meshes/door_nocollision.nif')
    testing.runLocalTest(player, 'a door without collision bars no path - way', false)

    open:remove()
    coroutine.yield()
end)

testing.registerGlobalTest('UTF-8 characters', function()
    testing.expectEqual(utf8.codepoint("😀"), 0x1F600)

    local chars = {}

    for codepoint = 0, 0x10FFFF do
        local char = utf8.char(codepoint)
        local charSize = string.len(char)

        testing.expect(not chars[char], nil, "Duplicate UTF-8 character: " .. char)
        chars[char] = true

        if codepoint <= 0x7F then
            testing.expectEqual(charSize, 1)
        elseif codepoint <= 0x7FF then
            testing.expectEqual(charSize, 2)
        elseif codepoint <= 0xFFFF then
            testing.expectEqual(charSize, 3)
        elseif codepoint <= 0x10FFFF then
            testing.expectEqual(charSize, 4)
        end

        testing.expectEqual(utf8.codepoint(char), codepoint)
        testing.expectEqual(utf8.len(char), 1)
    end
end)

testing.registerGlobalTest('UTF-8 strings', function()
    local utf8str = "Hello, 你好, 🌎!"

    local str = ""
    for utf_char in utf8str:gmatch(utf8.charpattern) do
        str = str .. utf_char
    end
    testing.expectEqual(str, utf8str)

    testing.expectEqual(utf8.len(utf8str), 13)
    testing.expectEqual(utf8.offset(utf8str, 9), 11)
end)

testing.registerGlobalTest('memory limit', function()
    local ok, err = pcall(function()
        local t = {}
        local n = 1
        while true do
            t[n] = n
            n = n + 1
        end
    end)
    testing.expectEqual(ok, false, 'Script reaching memory limit should fail')
    testing.expectEqual(err, 'not enough memory')
end)

testing.registerGlobalTest('vfs', function()
    local file = 'test_vfs_dir/lines.txt'
    local nosuchfile = 'test_vfs_dir/nosuchfile'
    testing.expectEqual(vfs.fileExists(file), true, 'lines.txt should exist')
    testing.expectEqual(vfs.fileExists(nosuchfile), false, 'nosuchfile should not exist')

    local expectedLines = { '1', '2', '', '4' }
    local getLine = vfs.lines(file)
    for _,v in pairs(expectedLines) do
        testing.expectEqual(getLine(), v)
    end
    testing.expectEqual(getLine(), nil, 'All lines should have been read')
    local ok = pcall(function()
        vfs.lines(nosuchfile)
    end)
    testing.expectEqual(ok, false, 'Should not be able to read lines from nonexistent file')

    local getPath = vfs.pathsWithPrefix('test_vfs_dir/')
    testing.expectEqual(getPath(), file)
    testing.expectEqual(getPath(), nil, 'All paths should have been read')

    local handle = vfs.open(file)
    testing.expectEqual(vfs.type(handle), 'file', 'File should be open')
    testing.expectEqual(handle.fileName, file)

    local n1, n2, _, l3, l4 = handle:read("*n", "*number", "*l", "*line", "*l")
    testing.expectEqual(n1, 1)
    testing.expectEqual(n2, 2)
    testing.expectEqual(l3, '')
    testing.expectEqual(l4, '4')

    testing.expectEqual(handle:seek('set', 0), 0, 'Reading should happen from the start of the file')
    testing.expectEqual(handle:read("*a"), '1\n2\n\n4')

    testing.expectEqual(handle:close(), true, 'File should be closeable')
    testing.expectEqual(vfs.type(handle), 'closed file', 'File should be closed')

    handle = vfs.open(nosuchfile)
    testing.expectEqual(handle, nil, 'vfs.open should return nil on nonexistent files')

    getLine = vfs.open(file):lines()
    for _,v in pairs(expectedLines) do
        testing.expectEqual(getLine(), v)
    end
end)

testing.registerGlobalTest('commit crime', function()
    local player = initPlayer()
    testing.expectEqual(player == nil, false, 'A viable player reference should exist to run `commit crime`')
    testing.expectEqual(I.Crimes == nil, false, 'Crimes interface should be available in global contexts')

    -- Reset crime level to have a clean slate
    types.Player.setCrimeLevel(player, 0)
    testing.expectEqual(I.Crimes.commitCrime(player, { type = types.Player.OFFENSE_TYPE.Theft, victim = player, arg = 100}).wasCrimeSeen, false, "Running the crime with the player as the victim should not result in a seen crime")
    testing.expectEqual(I.Crimes.commitCrime(player, { type = types.Player.OFFENSE_TYPE.Theft, arg = 50 }).wasCrimeSeen, false, "Running the crime with no victim and a type shouldn't raise errors")
    testing.expectEqual(I.Crimes.commitCrime(player, { type = types.Player.OFFENSE_TYPE.Murder }).wasCrimeSeen, false, "Running a murder crime should work even without a victim")

    -- Create a mockup target for crimes
    local victim = world.createObject(types.NPC.record(player).id)
    victim:teleport(player.cell, player.position + util.vector3(0, 300, 0))
    coroutine.yield()

    -- Reset crime level for testing with a valid victim
    types.Player.setCrimeLevel(player, 0)
    testing.expectEqual(I.Crimes.commitCrime(player, { victim = victim, type = types.Player.OFFENSE_TYPE.Theft, arg = 50 }).wasCrimeSeen, true, "Running a crime with a valid victim should notify them when the player is not sneaking, even if it's not explicitly passed in")
    testing.expectEqual(types.Player.getCrimeLevel(player), 0, "Crime level should not change if the victim's alarm value is low and there's no other witnesses")
end)

-- An NPC of the player's record at `offset` from the player, still, taking the blows it is sent (`struck.lua`).
local function placeStruck(player, offset)
    local npc = world.createObject(types.NPC.record(player).id)
    npc:addScript('struck.lua')
    npc:teleport(player.cell, player.position + offset)
    return npc
end

local function waitFrames(count)
    for _ = 1, count do
        coroutine.yield()
    end
end

-- A murder needs a witness who sees it, as every crime does: Morrowind.exe charges none for a kill no one detected
-- (upstream #8818). The victim dead, a witness blind to everything reports nothing; the same witness seeing again
-- reports it. The victim is blind too: one still in its death animation sees its murder, though it reports nothing.
testing.registerGlobalTest('a murder needs a witness who sees it', function()
    local player = initPlayer()
    local victim = placeStruck(player, util.vector3(0, 300, 0))
    local witness = placeStruck(player, util.vector3(300, 0, 0))
    waitFrames(2)
    victim:sendEvent('Blind', 10000)
    waitFrames(2)
    victim:sendEvent('Die')
    waitFrames(3)
    testing.expectEqual(types.Actor.isDead(victim), true, 'The victim should be dead before its murder is committed')

    witness:sendEvent('Blind', 10000)
    waitFrames(2)
    testing.expectEqual(I.Crimes.commitCrime(player, { victim = victim, type = types.Player.OFFENSE_TYPE.Murder }).wasCrimeSeen,
        false, 'A witness blind to the murder should not report it')
    witness:sendEvent('Blind', -10000)
    waitFrames(2)
    testing.expectEqual(I.Crimes.commitCrime(player, { victim = victim, type = types.Player.OFFENSE_TYPE.Murder }).wasCrimeSeen,
        true, 'A witness who sees the murder should report it')

    victim:remove()
    witness:remove()
end)

-- A blow is the victim's to report once it has taken it: one it lives through is an assault, at iCrimeAttack, and one
-- that kills it is no assault besides the murder, which Morrowind.exe charges none for unseen (upstream #8818). Each
-- victim's alarm is the highest, so a report it makes lands its bounty.
testing.registerGlobalTest('a blow that kills reports no assault', function()
    local player = initPlayer()
    local hurt = placeStruck(player, util.vector3(0, 300, 0))
    local slain = placeStruck(player, util.vector3(300, 0, 0))
    waitFrames(2)
    hurt:sendEvent('Alarm', 100)
    slain:sendEvent('Alarm', 100)
    waitFrames(2)
    local blow = function(health)
        return { attacker = player, successful = true, sourceType = 'melee', damage = { health = health } }
    end

    types.Player.setCrimeLevel(player, 0)
    hurt:sendEvent('Struck', blow(1))
    waitFrames(3)
    testing.expectEqual(types.Actor.isDead(hurt), false, 'The first victim should live through its blow')
    testing.expectEqual(types.Player.getCrimeLevel(player), core.getGMST('iCrimeAttack'),
        'A blow the victim lives through should be the assault it reports')

    hurt:remove()
    waitFrames(1)
    types.Player.setCrimeLevel(player, 0)
    slain:sendEvent('Struck', blow(1000000))
    waitFrames(3)
    testing.expectEqual(types.Actor.isDead(slain), true, 'The second victim should die of its blow')
    testing.expectEqual(types.Player.getCrimeLevel(player), 0, 'A blow that kills unseen should be no crime')

    slain:remove()
end)

testing.registerGlobalTest('record model property', function()
    local player = world.players[1]
    testing.expectEqual(types.NPC.record(player).model, 'meshes/basicplayer.dae')
end)

testing.registerGlobalTest('player approaches and attacks a creature', function()
    local player = initPlayer()
    world.createObject('basic_dagger1h', 1):moveInto(player)
    testing.runLocalTest(player, 'player approaches and attacks a creature')
end)

testing.registerGlobalTest('equipped weapon damages a stationary target', function()
    local player = initPlayer()
    local target = world.createObject('landracer')
    target:addScript('idle.lua')
    target:teleport(player.cell, player.position + util.vector3(0, 70, 0))
    world.createObject('basic_dagger1h', 1):moveInto(player)
    testing.runLocalTest(player, 'equipped weapon damages a stationary target', target)
    target:remove()
end)

testing.registerGlobalTest('owner of other objects should be read-only for local scripts', function()
    local player = initPlayer()
    local item = world.createObject('basic_dagger1h')
    item:teleport(player.cell, player.position + util.vector3(0, 70, 0))
    coroutine.yield()
    testing.runLocalTest(player, 'owner of other objects should be read-only for local scripts', item)
    item:remove()
end)

testing.registerGlobalTest('camera.getFocusRay should report the object under the crosshair', function()
    local player = initPlayer()
    local target = world.createObject(types.NPC.record(player).id)
    target:teleport(player.cell, player.position + util.vector3(0, 150, 0), util.transform.rotateZ(math.rad(180)))
    coroutine.yield()
    coroutine.yield()
    -- The spawned NPC dies with the test.
    local ok, err = pcall(testing.runLocalTest, player, 'camera.getFocusRay should report the object under the crosshair')
    target:remove()
    if not ok then
        error(err, 0)
    end
end)

testing.registerGlobalTestStep('dynamic record held by menu - create spell', function()
    local draft = core.magic.spells.createRecordDraft({ name = 'Spell held by a menu script', cost = 1 })
    local spell = world.createRecord(draft)
    storage.globalSection('TestDynamicRecord'):set('spellId', spell.id)
end)

testing.registerGlobalTestStep('load while teleporting - init player', function()
    local player = world.players[1]
    player:teleport('Museum of Wonders', util.vector3(0, -1500, 111), util.transform.rotateZ(math.rad(180)))
end)

testing.registerGlobalTestStep('load while teleporting - teleport', function()
    local player = world.players[1]
    local landracer = world.createObject('landracer')
    landracer:teleport(player.cell, player.position + util.vector3(0, 500, 0))
    coroutine.yield()

    local door = world.getObjectByFormId(core.getFormId('the_hub.omwaddon', 26))
    door:activateBy(player)
    coroutine.yield()

    landracer:teleport(player.cell, player.position)
end)

testing.registerGlobalTest('world.setGameTimeScale should not accept nan', function()
    local nan = 0.0 / 0.0
    local ok, err = pcall(function() world.setGameTimeScale(nan) end)
    testing.expectEqual(ok, false)
    testing.expectEqual(err, 'Value must be a finite number')
end)

testing.registerGlobalTest('openmw_aux.calendar should follow the game date', function()
    local variables = world.mwscript.getGlobalVariables()
    local startDay = variables.day
    local startWeekday = calendar.formatGameTime('*t').wday

    local function expectGameDate(when)
        local date = core.getDate()
        testing.expectEqual(date.day, variables.day, 'core.getDate day ' .. when)
        testing.expectEqual(date.month, variables.month + 1, 'core.getDate month ' .. when)
        testing.expectEqual(date.year, variables.year, 'core.getDate year ' .. when)
        testing.expectEqual(world.getDate().day, date.day, 'world.getDate day ' .. when)
        local t = calendar.formatGameTime('*t')
        testing.expectEqual(t.day, date.day, 'formatGameTime day ' .. when)
        testing.expectEqual(t.month, date.month, 'formatGameTime month ' .. when)
        testing.expectEqual(t.year, date.year, 'formatGameTime year ' .. when)
        testing.expectEqual(calendar.formatGameTime('%Y-%m-%d', core.getGameTime()), calendar.formatGameTime('%Y-%m-%d'),
            'formatGameTime of the game time ' .. when)
    end

    expectGameDate('on a new game')
    variables.day = startDay % 28 + 1
    expectGameDate('after a write to Day')
    testing.expectEqual(calendar.formatGameTime('*t').wday,
        (startWeekday + variables.day - startDay - 1) % calendar.daysInWeek + 1,
        'formatGameTime weekday after a write to Day')
    variables.day = startDay

    local gameTime = math.floor(core.getGameTime())
    testing.expectEqual(calendar.gameTime(calendar.formatGameTime('*t', gameTime)), gameTime,
        'gameTime of the formatGameTime date should be the same time')
    local epochTime = math.floor(calendar.epochTime())
    testing.expectEqual(calendar.epochTime(calendar.formatEpochTime('*t', epochTime)), epochTime,
        'epochTime of the formatEpochTime date should be the same time')
end)

testing.registerGlobalTest('weather.stormDirection should not accept a vector with a nan component', function()
    local nan = 0.0 / 0.0
    local ok, err = pcall(function() core.weather.records[1].stormDirection = util.vector3(nan, nan, nan) end)
    testing.expectEqual(ok, false)
    testing.expectEqual(err, 'Vector must contain finite numbers')
end)

testing.registerGlobalTest('mwscript magic interactions', function()
    local player = world.players[1]
    local script = world.mwscript.getGlobalScript('OpenMW_Tests', player)
    testing.expectEqual(script == nil, false, 'Expected mwscript OpenMW_Tests to be active')
    script.variables.state = 1
    local globals = world.mwscript.getGlobalVariables(player);
    globals.OpenMW_Tests_Failed = 0
    while script.variables.state ~= 0 and globals.OpenMW_Tests_Failed == 0 and script.isRunning do
        coroutine.yield()
    end
    testing.expectEqual(script.isRunning, true, 'OpenMW_Tests should not crash')
    testing.expectEqual(globals.OpenMW_Tests_Failed, 0, 'OpenMW_Tests should run without issue')
end)

testing.registerGlobalTest('openmw.util math conventions', function()
    -- Pins the semantics openmw.util exposes to mods, so any change to the
    -- underlying C++ math implementation or to the utilpackage bindings
    -- that alters observable Lua behaviour is caught here rather than
    -- silently breaking existing mods. See components/lua/utilpackage.cpp.

    -- v1 * v2 returns the DOT PRODUCT (a number). Not component-wise.
    local a = util.vector3(1, 2, 3)
    local b = util.vector3(4, 5, 6)
    testing.expectEqual(a * b, 32, 'util.vector3 * util.vector3 must be the dot product')
    testing.expectEqual(a:dot(b), 32, 'util.vector3:dot must equal *')

    -- v:length() returns the MAGNITUDE, not the component count.
    testing.expectEqualWithDelta(util.vector3(3, 4, 0):length(), 5, 1e-5, 'util.vector3:length is magnitude')
    testing.expectEqual(util.vector3(3, 4, 0):length2(), 25, 'util.vector3:length2 is magnitude squared')

    -- Cross product is exposed as :cross and is right-handed.
    local c = util.vector3(1, 0, 0):cross(util.vector3(0, 1, 0))
    testing.expectEqualWithDelta(c.x, 0, 1e-5, 'cross x')
    testing.expectEqualWithDelta(c.y, 0, 1e-5, 'cross y')
    testing.expectEqualWithDelta(c.z, 1, 1e-5, 'cross z (right-handed)')

    -- Vec2 * Vec2 is also the dot product.
    testing.expectEqual(util.vector2(1, 2) * util.vector2(3, 4), 11, 'util.vector2 * util.vector2 must be the dot product')

    -- Transform composition applies in REVERSE order (right-to-left).
    -- Documented at files/lua_api/openmw/util.lua:608-609.
    local rotPi = util.transform.rotateZ(math.pi)
    local move10x = util.transform.move(util.vector3(10, 0, 0))
    local v = util.vector3(1, 0, 0)
    -- (rotPi * move10x) applied to v: move10x first (v -> (11,0,0)), then rotPi (x flips -> -11).
    local moveThenRotate = (rotPi * move10x) * v
    testing.expectEqualWithDelta(moveThenRotate.x, -11, 1e-5, 'composition applies right operand first')
    -- (move10x * rotPi) applied to v: rotPi first ((1,0,0) -> (-1,0,0)), then move10x (+10 -> 9).
    local rotateThenMove = (move10x * rotPi) * v
    testing.expectEqualWithDelta(rotateThenMove.x, 9, 1e-5, 'composition applies right operand first (reverse case)')

    -- Transform:inverse round-trip.
    local roundTrip = rotPi:inverse() * (rotPi * v)
    testing.expectEqualWithDelta(roundTrip.x, 1, 1e-5, 'inverse round-trip x')
    testing.expectEqualWithDelta(roundTrip.y, 0, 1e-5, 'inverse round-trip y')
end)

testing.registerGlobalTest('load script generated static', function()
    local record = types.Static.records.OMW_Generated_Static
    testing.expectNotEqual(record, nil, 'OMW_Generated_Static should have been generated')
    testing.expectEqual(record.model, 'meshes/generatedonload.nif')
end)

testing.registerGlobalTest('load script generated apparatuses', function()
    local apparatus = types.Apparatus.records.OMW_Generated_Apparatus
    testing.expectNotEqual(apparatus, nil)
    testing.expectEqual(apparatus.name, 'Modified apparatus')
    testing.expectEqual(apparatus.model, 'meshes/a/modified.nif')
    testing.expectEqual(apparatus.icon, 'icons/a/modified.dds')
    testing.expectEqual(apparatus.mwscript, nil)
    testing.expectEqual(apparatus.type, types.Apparatus.TYPE.Calcinator)
    testing.expectEqual(apparatus.quality, 10)
    testing.expectEqual(apparatus.weight, 5.5)
    testing.expectEqual(apparatus.value, 450)

    local templated = types.Apparatus.records.OMW_Templated_Apparatus
    testing.expectEqual(templated.name, 'Templated apparatus')
    testing.expectEqual(templated.quality, apparatus.quality)
    local copied = types.Apparatus.records.OMW_Copied_Apparatus
    testing.expectEqual(copied.name, apparatus.name)
    testing.expectEqual(copied.type, apparatus.type)
    testing.expectEqual(types.Apparatus.records.OMW_Temporary_Apparatus, nil)
    testing.expectEqual(types.Apparatus.records.OMW_Invalid_Apparatus, nil)
end)

return {
    engineHandlers = {
        onUpdate = testing.updateGlobal,
    },
    eventHandlers = testing.globalEventHandlers,
}
