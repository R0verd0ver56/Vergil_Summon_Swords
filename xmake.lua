-- include subprojects
includes("lib/commonlibsse")

-- set project constants
set_project("SummonedSwords")
set_version("2.0.0")
set_license("GPL-3.0")
set_languages("c++23")
set_warnings("allextra")

-- add common rules
add_rules("mode.debug", "mode.releasedbg")
add_rules("plugin.vsxmake.autoupdate")

-- mod folder name for `xmake install` (xmake f --mod_name="...")
option("mod_name")
    set_default("Vergil's Summoned Swords")
    set_showmenu(true)
    set_description("Mod folder under XSE_TES5_MODS_PATH that `xmake install` copies the plugin into")
option_end()

-- define targets
target("SummonedSwords")
    add_rules("commonlibsse.plugin", {
        name = "SummonedSwords",
        author = "OmecaOne",
        description = "Vergil's Summoned Swords: SKSE port of the Papyrus summoned-sword spells"
    })

    -- `xmake install` copies the plugin into XSE_TES5_MODS_PATH/<mod_name> (a mod manager's mods folder)
    on_config(function(target)
        local mods = os.getenv("XSE_TES5_MODS_PATH")
        if mods then
            target:set("installdir", path.join(mods, get_config("mod_name") or "Vergil's Summoned Swords"))
        end
    end)

    -- add src files
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
    set_pcxxheader("src/pch.h")
    add_defines("_SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING")  -- src/API/SKSEMenuFramework.h uses <codecvt>
