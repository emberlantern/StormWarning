#include <Mod/CppUserModBase.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include <Unreal/UClass.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/SoftObjectPtr.hpp>
#include <LuaMadeSimple/LuaMadeSimple.hpp>
#include <filesystem>

using namespace RC::Unreal;

// A C++ side mod for Storm Warning, specifically used to aid in loading assets concurrently when not in a load screen
class StormWarningMod : public RC::CppUserModBase
{
public:
    static inline std::string s_ModName_Extern;

    // Helper for loading things mid-level
    static inline UClass* s_helperClass = nullptr;

    // The helper responsible for pinning the asteroid logic when loaded
    static inline UObject* s_asteroidLogicHelper = nullptr;
    static inline UClass* s_asteroidLogicClass = nullptr;

    // Is the player inside the storm?
    static inline bool s_inStorm = false;

    static void Log(std::string text, LogLevel::LogLevel logLevel = LogLevel::Verbose)
    {
        std::string newText = "[" + s_ModName_Extern + "_CPP] " + text;

        switch (logLevel)
        {
        case LogLevel::Verbose:
            Output::send<LogLevel::Verbose>(std::filesystem::path(newText).wstring());
            break;
        case LogLevel::Error:
            Output::send<LogLevel::Error>(std::filesystem::path(newText).wstring());
            break;
        case LogLevel::Warning:
            Output::send<LogLevel::Warning>(std::filesystem::path(newText).wstring());
            break;
        default:
            Output::send<LogLevel::Default>(std::filesystem::path(newText).wstring());
            break;
        }
    }

    // Starts the load of the asteroid logic in the background
    static bool loadAsteroidLogic()
    {
        // Can't finish the load with no helper
        if (!s_asteroidLogicHelper) {
            Log("loadAsteroidLogic: Error - No asteroid helper", LogLevel::Error);
            return false;
        }

        // Get a pointer to the asteroid logic helper's ClassToAsyncLoad field to assign to the asteroid logic class
        TSoftClassPtr<UObject>* slot = s_asteroidLogicHelper->GetValuePtrByPropertyNameInChain<TSoftClassPtr<UObject>>(STR("ClassToAsyncLoad"));
        if (slot == nullptr) {
            Log("loadAsteroidLogic: Error - Null slot", LogLevel::Error);
            return false;
        }

        // Assign the asteroid logic class to the async load field
        *slot = TSoftClassPtr<UObject>(FSoftObjectPath(FString(
            STR("/Game/Gameplay/GameplayEvents/Asteroid/BP_AsteroidEventLogic.BP_AsteroidEventLogic_C")
        )));


        // Find the function's begin point and hit "go"
        auto* fn = s_asteroidLogicHelper->GetFunctionByNameInChain(STR("__InternalBegin"));
        if (!fn) {
            Log("loadAsteroidLogic: Error - No fn", LogLevel::Error);
            return false;
        }
        s_asteroidLogicHelper->ProcessEvent(fn, nullptr);

        Log("Asteroid Logic Loading...");
        return true;
    }

    struct OnLoadedParams { UClass* Loaded; };

    auto on_lua_start(
        RC::LuaMadeSimple::Lua& lua,
        RC::LuaMadeSimple::Lua& main_lua,
        RC::LuaMadeSimple::Lua& async_lua,
        RC::LuaMadeSimple::Lua* hook_lua
    ) -> void override
    {
        // TODO: Redo this a little to be more like 'l.set_bool(loadAsteroidLogic()'
        lua.register_function("StormWarning_LoadAsteroidLogic", [](const RC::LuaMadeSimple::Lua& l) -> int {
            if (loadAsteroidLogic())
            {
                l.set_bool(true);
                return 1;
            }

            Log("Could not load asteroid logic", LogLevel::Error);
            l.set_bool(false);
            return 1;
        });

        // Check if the asteroid logic has been loaded. Keep checking until it returns true
        lua.register_function("StormWarning_CheckAsteroidLogic", [](const RC::LuaMadeSimple::Lua& l) -> int {
            if (s_asteroidLogicClass)
                l.set_bool(s_asteroidLogicClass->IsRootSet());
            else
                l.set_bool(false);
            return 1;
        });
        
        // On preload, retire the helper for this junction
        lua.register_function("StormWarning_Preload", [](const RC::LuaMadeSimple::Lua& l) -> int {
            Log("StormWarning_Preload (deconstructing)");
            if (s_helperClass)
            {
                s_helperClass->ClearRootSet();
                s_helperClass = nullptr;
            }
            if (s_asteroidLogicHelper)
            {
                s_asteroidLogicHelper->ClearRootSet();
                s_asteroidLogicHelper = nullptr;
            }
            if (s_asteroidLogicClass)
            {
                s_asteroidLogicClass->ClearRootSet();
                s_asteroidLogicClass = nullptr;
            }
            return 0;
        });

        // On postload, pin the helper for later
        lua.register_function("StormWarning_Postload", [](const RC::LuaMadeSimple::Lua& l) -> int {
            Log("StormWarning_Postload (pinning helper loader)");

            // Load the helper class and pin it
            s_helperClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, 
                STR("/Game/Systems/ScriptingLibraries/Helpers/BP_FAF_AsyncLoadActorAtTransform.BP_FAF_AsyncLoadActorAtTransform_C"));
            if (!s_helperClass) {
                Log("StormWarning_Postload: Error - Couldn't find helper class", LogLevel::Error);
                l.set_bool(false);
                return 1;
            }
            s_helperClass->SetRootSet();

            // Create a helper and assign it to the ambience manager for safekeeping
            UObject* ambienceManager = UObjectGlobals::FindFirstOf(STR("BP_AmbienceManager_C"));
            if (!ambienceManager) {
                Log("StormWarning_Postload: Error - Couldn't find ambience manager", LogLevel::Error);
                l.set_bool(false);
                return 1;
            }

            s_asteroidLogicHelper = UObjectGlobals::StaticConstructObject(FStaticConstructObjectParameters(s_helperClass, ambienceManager));
            if (!s_asteroidLogicHelper) {
                Log("StormWarning_Postload: Error - Couldn't construct asteroid logic helper", LogLevel::Error);
                l.set_bool(false);
                return 1;
            }
            s_asteroidLogicHelper->SetRootSet();

            Log("StormWarning_Postload: Success", LogLevel::Default);
            l.set_bool(true);
            return 1;
        });

        // When the helper says something loaded, find the loaded class and pin it if needed
        lua.register_function("StormWarning_OnHelperLoaded", [](const RC::LuaMadeSimple::Lua& l) -> int {
            int64_t addr = l.get_integer();
            if (addr == reinterpret_cast<int64_t>(s_asteroidLogicHelper)) {
                s_asteroidLogicClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr,
                    STR("/Game/Gameplay/GameplayEvents/Asteroid/BP_AsteroidEventLogic.BP_AsteroidEventLogic_C"));

                if (s_asteroidLogicClass)
                    s_asteroidLogicClass->SetRootSet();
                else
                    Log("StormWarning_OnHelperLoaded: Error - Couldn't find asteroid logic class");
            }

            return 0;
        });
    }

    StormWarningMod() : CppUserModBase()
    {
        s_ModName_Extern = "StormWarning";

        ModName = std::filesystem::path(s_ModName_Extern).wstring();
        ModVersion = STR("0.1");
        ModDescription = STR("A mod designed to make storms more dynamic (and difficult)");
        ModAuthors = STR("EmberLantern");
        // Do not change this unless you want to target a UE4SS version
        // other than the one you're currently building with somehow.
        //ModIntendedSDKVersion = STR("2.6");

        Log("CPP Side Loaded.", LogLevel::Default);
        
        //RC::Output::send<LogLevel::Verbose>(STR("CPP Side Loaded."));
    }

    ~StormWarningMod() override
    {
    }

    void StartLoad(std::string path)
    {

    }
};

#define MY_AWESOME_MOD_API __declspec(dllexport)
extern "C"
{
    MY_AWESOME_MOD_API RC::CppUserModBase* start_mod()
    {
        return new StormWarningMod();
    }

    MY_AWESOME_MOD_API void uninstall_mod(RC::CppUserModBase* mod)
    {
        delete mod;
    }
}