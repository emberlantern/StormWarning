-- *****TUNING VARIABLES*****

-- Determines the time range in which asteroids could start falling after the storm starts (in seconds)
local ASTEROID_SPAWN_TIMER_MIN = 30
local ASTEROID_SPAWN_TIMER_MAX = 45

-- ***********CODE***********

local UEHelpers = require("UEHelpers")

local MOD_NAME <const> = "Storm Warning"
local MOD_ID <const> = "StormWarning"

function Log(text)
    print("[" .. MOD_ID .. "_LUA] " .. text .. "\n")
end

-- When more than 1 type of effect, there will be a table of states
local StormStates = {
    IDLE = "IDLE",
    WAITING = "WAITING",
    LOADING = "LOADING",
    ACTIVE = "ACTIVE"
}
local asteroidStormState = StormStates.IDLE

-- Constants for managing loading of assets
local STORM_MANAGER_ASSET_LOC = "/Game/Systems/Managers/BP_StormManager"
local STORM_MANAGER_CLASS = STORM_MANAGER_ASSET_LOC .. ".BP_StormManager_C"

local PROGRESSON_MANAGER_ASSET_LOC = "/Game/Systems/Managers/BP_ProgressionManager"
local PROGRESSION_MANAGER_CLASS = PROGRESSON_MANAGER_ASSET_LOC .. ".BP_ProgressionManager_C"

local ASTEROID_ASSET_LOC = "/Game/Gameplay/GameplayEvents/Asteroid/BP_AsteroidEventLogic"
local ASTEROID_CLASS = ASTEROID_ASSET_LOC .. ".BP_AsteroidEventLogic_C"

local HELPER_ASSET_LOC = "/Game/Systems/ScriptingLibraries/Helpers/BP_FAF_AsyncLoadActorAtTransform"
local HELPER_ASSET = HELPER_ASSET_LOC .. ".BP_FAF_AsyncLoadActorAtTransform"
local HELPER_CLASS = HELPER_ASSET .. "_C"

-- The state of the asteroid rain logic. Nil if inactive, contains event logic when active
local asteroidEventLogic = nil
local function SetAsteroidRain(state)
    -- Turn the asteroid rain on
    if state then
        -- Load the asteroid class which should already be pinned by the C++ via the helper
        local asteroidClass = StaticFindObject(ASTEROID_CLASS)
        if asteroidClass:IsValid() then
            -- Spawn the logic actor
            local world = UEHelpers:GetWorld()
            asteroidEventLogic = world:SpawnActor(asteroidClass, {X=0,Y=0,Z=0}, {Pitch=0,Yaw=0,Roll=0})
            Log("Asteroids ON")
        else
            Log("Asteroid logic could not instantiate")
        end
    -- Disable the asteroid rain logic
    else
        if asteroidEventLogic and asteroidEventLogic:IsValid() then
            asteroidEventLogic:K2_DestroyActor()
            asteroidEventLogic = nil
            Log("Asteroids OFF")
            return
        end
    end
end


local startTimer_handle
local startLogicOnLoaded_handle
-- The logic that drives the storm modifications
local function DoStormLogic()
    -- When you load back in during a storm, the storm entered hook fires twice, this catches it
    if asteroidStormState ~= StormStates.IDLE then
        Log("Double-fired and caught")
        return
    end

    asteroidStormState = StormStates.WAITING
    
    -- Data regarding the waiting period between entering the storm and dropping the asteroids
    local randomTimeSecs = math.random(ASTEROID_SPAWN_TIMER_MIN, ASTEROID_SPAWN_TIMER_MAX)
    local gameplayStats = StaticFindObject("/Script/Engine.Default__GameplayStatics")
    local world = UEHelpers:GetWorld()
    local startTimeSecs = gameplayStats:GetTimeSeconds(world)

    -- Every second, poll the game time so that pausing does not affect the drop time
    startTimer_handle = LoopInGameThreadWithDelay(1000, function()
        if gameplayStats:GetTimeSeconds(world) > startTimeSecs + randomTimeSecs then
            -- Start loading the asteroid logic, then wait for it to be loaded
            StormWarning_LoadAsteroidLogic()
            startLogicOnLoaded_handle = LoopInGameThreadWithDelay(250, function()
                -- When the logic is loaded, start the asteroid rain
                if StormWarning_CheckAsteroidLogic() then
                    asteroidStormState = StormStates.ACTIVE
                    SetAsteroidRain(true)
                    -- Stop running the loading check loop
                    CancelDelayedAction(startLogicOnLoaded_handle)
                end
            end)
            -- Stop running the waiting loop
            CancelDelayedAction(startTimer_handle)
        end
    end)
end

-- Runs at the start of the loading screen
local function PreLevelChange(Context, NextMap)
    Log("***PRE LEVEL CHANGE***")

    -- Make sure the asteroid rain is off to start
    asteroidStormState = StormStates.IDLE
    SetAsteroidRain(false)

    -- Cancel any loading or waiting that was in progress
    if startLogicOnLoaded_handle then
        CancelDelayedAction(startLogicOnLoaded_handle)
        startLogicOnLoaded_handle = nil
    end
    if startTimer_handle then
        CancelDelayedAction(startTimer_handle)
        startTimer_handle = nil
    end
    
    -- Call the C++ preload stuff to clear out the memory
    StormWarning_Preload()
end

local stormManagerLoaded = false
-- Register any functions that must be run when the player interacts with the storm
--   (like entering/exiting it)
local function RegisterStormManager()
    if stormManagerLoaded then return end

    -- When the player enters the storm, set the storm logic running, 
    --   loading each asset as they are needed in the background.
    RegisterHook(STORM_MANAGER_CLASS .. ":EnterStrongStormPlayer", function(Context) 
        Log("***ENTERED STRONG STORM***")
        DoStormLogic()
    end)
    Log("---Registered Storm Manager---")
    stormManagerLoaded = true
end

-- Either register the storm manager now or when it's available
if StaticFindObject(STORM_MANAGER_CLASS):IsValid() then
    RegisterStormManager()
else
    NotifyOnNewObject(STORM_MANAGER_CLASS, function()
        RegisterStormManager()
    end)
end


local progressionLoaded = false
-- Register any functions that must be run when the player loads/unloads a level
local function RegisterProgressionManager()
    -- Only run 1x (will be triggered if the manager is ever reloaded, no want)
    if progressionLoaded then return end

    -- When the level is pre-loaded, this means the escape is done, so disable the logic
    RegisterHook(PROGRESSION_MANAGER_CLASS .. ":K2_PreLevelChange", PreLevelChange)
    
    -- When the level is post-loaded, this means the player is loading into a level 
    --   and we should make sure the loading helper is loaded
    RegisterHook(PROGRESSION_MANAGER_CLASS .. ":K2_PostLevelChange", function(Context, NextMap)
        Log("***POST LEVEL CHANGE***")
        LoadAsset(HELPER_ASSET)
        StormWarning_Postload()
    end)
    Log("---Registered Progression Manager---")
    progressionLoaded = true
end

-- Either register the prog manager now or when it's available
if StaticFindObject(PROGRESSION_MANAGER_CLASS):IsValid() then
    RegisterProgressionManager()
else
    NotifyOnNewObject(PROGRESSION_MANAGER_CLASS, function()
        RegisterProgressionManager()
    end)
end

-- When the mod starts up, register the helper asset to ask C++ if it should load any logic based on what was loaded
local function SetupLoad()
    LoadAsset(HELPER_ASSET)
    RegisterHook(HELPER_CLASS .. ":OnLoaded_9EFA7F894E7B01334B27C7855FBFFCA5", function(Context, Loaded)
        StormWarning_OnHelperLoaded(Context:get():GetAddress())
    end)
    Log("Helper loader registered.")
end
ExecuteInGameThread(SetupLoad)

Log("Lua Side Loaded.")
