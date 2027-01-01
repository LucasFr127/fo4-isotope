-- SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

set_xmakever("3.0.0")
set_policy("package.requires_lock", true)
set_policy("package.precompiled", false)
set_toolchains("msvc")

set_allowedplats("windows")
set_allowedarchs("windows|x64")
set_allowedmodes("debug", "releasedbg")
set_defaultplat("windows")
set_defaultarchs("windows|x64")
set_defaultmode("debug")

if is_mode("debug") then
    set_runtimes("MTd")
else
    set_runtimes("MT")
end

if not os.isdir("lib/commonlibf4") then
    os.raise(
        "Missing lib/commonlibf4. Run git submodule update --init --recursive.")
end

-- CommonLib is included before defining FO4Isotope targets so its shared
-- targets and rules are available. The custom plugin rule below deliberately
-- uses the lower-level commonlib.plugin rule because FO4Isotope supplies its
-- own PluginVersion.cpp.
includes("lib/commonlibf4")

set_project("FO4Isotope")
set_version("1.5.1")
set_license("LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions")
set_languages("c++23")
set_warnings("allextra")
set_encodings("utf-8")
add_defines("NOMINMAX")

add_rules("mode.debug", "mode.releasedbg")
add_rules("plugin.vsxmake.autoupdate")

-- SimpleIni reads and writes the INI. CommonLib's optional INI
-- support stays off; it requests this same version.
add_requires("simpleini v4.25")

option("fo4hdr_build_tests")
    set_default(true)
    set_showmenu(true)
option_end()

option("fo4hdr_use_pch")
    set_default(true)
    set_showmenu(true)
    set_description("Use the plugin-only precompiled header")
option_end()

rule("fo4hdr.plugin")
    add_deps("commonlib.plugin")

    on_load(function (target)
        target:data_set(
            "commonlib.plugin.config",
            target:extraconf("rules", "fo4hdr.plugin"))
        target:data_set(
            "commonlib.plugin.package",
            { prefixdir = "Data" })
    end)

    on_config(function (target)
        target:add("deps", "commonlibf4")

        local stage = path.join(os.projectdir(), "dist")
        target:set(
            "installdir",
            path.join(
                stage,
                "universal",
                "Data"))

        target:add(
            "installfiles",
            target:targetfile(),
            { prefixdir = "F4SE/Plugins" })
        target:add(
            "installfiles",
            target:symbolfile(),
            { prefixdir = "F4SE/Plugins" })
    end)
rule_end()

target("fo4hdr-shaders")
    set_kind("phony")
    set_default(false)
    -- Consumers need the generated headers before their compilation starts.
    set_policy("build.fence", true)

    on_build(function (target)
        local depend = import("core.project.depend")
        local json = import("core.base.json")

        local pwsh = os.getenv("FO4HDR_PWSH") or "pwsh"
        if os.isdir(pwsh) then
            pwsh = path.join(pwsh, "pwsh.exe")
        end
        local script = path.join(
            os.projectdir(), "scripts", "compile-shaders.ps1")
        local outputdir = path.join(
            os.projectdir(), "build", "generated")
        local dependency_json = os.iorunv(pwsh, {
            "-NoProfile",
            "-File",
            script,
            "-OutputDirectory",
            outputdir,
            "-PrintDependencyInfo"
        })
        local dependency = json.decode(dependency_json)
        local files = {
            script,
            path.join(os.projectdir(), "versions.lock.json"),
            dependency.compilerPath
        }
        table.join2(files, os.files(path.join(
            os.projectdir(), "scripts", "internal", "*.ps1")))
        table.join2(
            files,
            os.files(path.join(os.projectdir(), "shaders", "**.hlsl")))
        table.join2(
            files,
            os.files(path.join(os.projectdir(), "shaders", "**.hlsli")))
        table.join2(
            files,
            os.files(path.join(
                os.projectdir(), "tests", "shader", "**.hlsl")))
        table.join2(
            files,
            os.files(path.join(
                os.projectdir(), "tests", "shader", "**.hlsli")))
        -- Contents as well as dates: a shader saved while this step runs looks older than
        -- the marker written after it.
        table.sort(files)
        local contents = {}
        for _, file in ipairs(files) do
            table.insert(contents, hash.sha256(file))
        end
        -- Treat outputs as dependencies so deleting any artifact regenerates it.
        table.join2(files, dependency.outputs)
        table.sort(files)
        local compiler_identity =
            dependency.compilerPath .. "|" .. dependency.compilerVersion
        depend.on_changed(function ()
            os.execv(pwsh, {
                "-NoProfile",
                "-File",
                script,
                "-OutputDirectory",
                outputdir,
                "-FxcPath",
                dependency.compilerPath
            })
        end, {
            -- Both build modes use this output, so whichever builds second skips it.
            dependfile = path.join(outputdir, "shaders.d"),
            files = files,
            values = { compiler_identity, table.concat(contents) }
        })
    end)
target_end()

target("fo4hdr-core")
    set_kind("static")
    set_default(true)
    -- Optimized in Debug too, because the tests run this math millions of times. The
    -- debug runtime still checks its containers and the heap.
    set_optimize("fastest")
    add_files("src/tonemap/**.cpp")
    add_files("src/runtime/**.cpp")
    add_files(
        "src/hooks/GraphicsHookSupport.cpp",
        "src/hooks/HookOwnership.cpp",
        "src/hooks/PeIat.cpp")
    add_files(
        "src/config/ConfigurationText.cpp",
        "src/config/HdrSettings.cpp",
        "src/config/PluginConfiguration.cpp",
        "src/config/SceneConfiguration.cpp",
        "src/config/SceneSettings.cpp",
        "src/config/SettingsPersistence.cpp",
        "src/config/SplitTone.cpp")
    add_packages("simpleini")
    add_files(
        "src/output/RenderPipelineContract.cpp",
        "src/output/NativeLutObservation.cpp",
        "src/output/WeatherGradeResponse.cpp",
        "src/output/NativeMenuState.cpp",
        "src/output/ArmorUiComposition.cpp")
    add_files(
        "src/output/Hdr10Color.cpp",
        "src/output/HdrActivationPolicy.cpp",
        "src/output/PerHue.cpp",
        "src/output/PerformanceStatistics.cpp")
    add_headerfiles("include/FO4Isotope/**.hpp")
    add_includedirs("include", { public = true })
    -- Community Shaders' public C API header, retained byte for byte.
    add_includedirs("third_party/community-shaders/upstream", { public = true })
target_end()

target("fo4hdr-renderer")
    set_kind("static")
    set_default(true)
    add_deps("fo4hdr-core", "fo4hdr-shaders", "dearmoddingui-api")
    add_files("src/graphics/**.cpp")
    add_files("src/ui/**.cpp")
    add_files("build/generated/FO4Isotope/ShippingShaders.generated.cpp", {always_added = true})
    add_headerfiles("include/FO4Isotope/**.hpp")
    add_includedirs("include", { public = true })
    add_includedirs(path.join(os.projectdir(), "build", "generated"))
    add_syslinks("d3d11", "dxgi", "dxguid", "user32", { public = true })

target_end()

target("FO4Isotope")
    add_rules("fo4hdr.plugin", {
        name = "FO4Isotope",
        author = "Lucas Farias",
        description =
            "CommonLibF4 HDR output plugin for Fallout 4"
    })
    -- CommonLib's rule would install as soon as the DLL links, and xmake refuses to install
    -- while another default target is still building. build.ps1 stages after the whole build.
    set_values("commonlib.plugin.install", false)
    add_deps("fo4hdr-core", "fo4hdr-renderer")
    add_files("src/plugin/**.cpp")
    add_includedirs("include")
    add_syslinks("bcrypt", "d3d11", "dxgi", "dxguid", "user32", "gdi32")
    if has_config("fo4hdr_use_pch") then
        set_pcxxheader("src/plugin/PluginPch.hpp")
    end

    add_files("src/game/**.cpp", "runtime/PluginVersion.cpp")
target_end()

if has_config("fo4hdr_build_tests") then
    -- The CPU references both test programs compare against, optimized like the core.
    target("fo4hdr-test-references")
        set_kind("static")
        set_optimize("fastest")
        add_deps("fo4hdr-core")
        add_files("tests/support/reference/**.cpp")
    target_end()

    target("fo4hdr-tests")
        set_kind("binary")
        set_rundir("$(projectdir)")
        set_default(true)
        add_deps("fo4hdr-core", "fo4hdr-test-references")
        add_files("tests/unit/**.cpp")
        add_files("tests/shader/ShaderTestOptions.cpp")
        add_files("src/game/ImageSpaceState.cpp")
        add_syslinks("bcrypt", "d3d11", "user32")
        add_files("src/ui/SettingsStatus.cpp")
        -- The pages are plain data, so their structure has unit tests.
        add_files("src/ui/SettingsFields.cpp", "src/ui/ColorPages.cpp", "src/ui/DisplayPages.cpp",
            "src/ui/SigmoidSettings.cpp", "src/ui/FlimSettings.cpp", "src/ui/BasecurveSettings.cpp",
            "src/ui/DcfSettings.cpp", "src/ui/WeatherResponsePage.cpp", "src/ui/LocalToneMappingPage.cpp",
            "src/ui/ColorProcessingPage.cpp", "src/ui/LightingPage.cpp", "src/ui/FogPage.cpp",
            "src/ui/SkyPage.cpp", "src/ui/DiagnosticsPage.cpp", "src/ui/SceneSwitch.cpp",
            "src/ui/SettingsList.cpp", "src/ui/ColorWheel.cpp", "src/ui/ToneCurvePage.cpp",
            "src/ui/ToneCurveDrag.cpp")
        add_files("src/graphics/OperatorLutWorker.cpp")
        add_files("src/graphics/d3d11/ContextQuerySafety.cpp",
            "src/graphics/d3d11/ScopedD3D11ComputeConstantBuffer.cpp")
        add_includedirs("include", "src/config", "src/game", "src/graphics", "src/ui",
            "src/runtime", "src/tonemap", "tests/support")
    target_end()

    target("fo4hdr-shader-tests")
        set_kind("binary")
        set_default(true)
        add_deps("fo4hdr-core", "fo4hdr-test-references", "fo4hdr-shaders", "fo4hdr-renderer")
        add_files("tests/shader/**.cpp")
        add_files("tests/support/d3d11/**.cpp")
        add_files("build/generated/FO4Isotope/TestShaders.generated.cpp", {always_added = true})
        add_files("src/graphics/d3d11/**.cpp")
        add_files("src/graphics/passes/AffineGradePass.cpp",
            "src/graphics/passes/ArmorEncodedComposition.cpp",
            "src/graphics/resources/AffineResources.cpp",
            "src/graphics/resources/SharedUiComposition.cpp")
        add_includedirs(
            "include", "src/graphics", "src/tonemap", "tests/support",
            path.join(os.projectdir(), "build", "generated"))
        add_syslinks("d3d11", "dxgi", "user32")

    target_end()

    target("fo4hdr-header-checks")
        set_kind("static")
        -- Whether a header compiles alone does not depend on the mode.
        set_default(is_mode("debug"))
        add_deps("fo4hdr-core", "fo4hdr-shaders", "commonlibf4")
        add_includedirs("include", ".", "src/config", "src/game", "src/graphics", "src/ui",
            "src/runtime", "tests/support",
            path.join(os.projectdir(), "build", "generated"))
        on_load(function (target)
            local headers = os.files("include/**.hpp")
            table.join2(headers, os.files("src/**.hpp"))
            table.join2(headers, os.files("tests/unit/**.hpp"))
            table.join2(headers, os.files("tests/shader/**.hpp"))
            table.join2(headers, os.files("tests/support/**.hpp"))
            table.sort(headers)
            local outputdir = path.join(os.projectdir(), "build", "header-checks")
            os.mkdir(outputdir)
            for _, header in ipairs(headers) do
                local include = header:gsub("\\", "/")
                local output = path.join(outputdir, include:gsub("/", "_") .. ".cpp")
                local content = '#include "' .. include .. '"\n'
                if not os.isfile(output) or io.readfile(output) ~= content then
                    io.writefile(output, content)
                end
                target:add("files", output)
            end
        end)
    target_end()
end
