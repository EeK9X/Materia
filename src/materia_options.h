// materia_options.h -- Materia's settings table, shared by Materia.exe and the loader (in-game Materia window).
// Each option: key (saved in ff7r_loader.ini [Configurator] as the choice label), page, label, help, target, modes,
// preset choices and the choices with the lines they write. Keep labels stable: both programs match them.
#pragma once
#include <wchar.h>
#include <string>

// ---------------------------------------------------------------- option schema
// Pages of Materia's window (P_DISPLAY..P_FIXES are the Settings tab's sub-pages; the in-game window shows four of them).
enum Page { P_SETUP, P_DISPLAY, P_IMAGE, P_QUALITY, P_PERF, P_FIXES, P_TOOLS, P_MODS, P_OPTIONS, P_ABOUT, P_COUNT };
[[maybe_unused]] static const wchar_t* PAGE_NAMES[P_COUNT] = { L"Setup", L"Display", L"Image", L"Quality", L"Performance", L"Fixes",
                                                               L"Tools", L"Mods", L"Options", L"About" };

enum Tgt { T_RUN, T_START, T_LOADER, T_GAME, T_MOD };   // CVar payload files, Engine.ini, ff7r_loader.ini, game options file, mod settings
enum Stack { ST_DX11, ST_DX12, ST_DX12N, ST_OFF, ST_LUMA12, ST_COUNT };
enum { M_DX11 = 1, M_DX12 = 2, M_DX12N = 4, M_OFF = 8, M_LUMA12 = 16, M_ALL = 31,
       M_LUMA = M_DX11 | M_LUMA12, M_NOLUMA = M_DX12 | M_DX12N | M_OFF, M_D3D12 = M_DX12 | M_DX12N | M_LUMA12 };
enum { PR_VANILLA, PR_RECOMMENDED, PR_COUNT };

struct Choice { const wchar_t* label; const char* lines; };
struct Opt {
    const wchar_t* key;
    int            page;
    const wchar_t* label;
    const wchar_t* help;
    int            tgt;
    int            modes;            // graphics modes the option applies to
    signed char    pre[PR_COUNT];    // choice for Vanilla / Recommended
    Choice         ch[10];
};

// Lines are "name value" (T_RUN, T_START) or "Section.Key=Value" (T_LOADER). A T_START line may start with
// "[Section]" to go to that Engine.ini section instead of [SystemSettings].
// Placeholders: {MODE} f or wf (fullscreen choice), {CUSTOM} the custom resolution box, {SCALE} the render scale box,
// {AUTOPOOL} pool from VRAM. T_MOD lines are read by the code that writes the mods' own settings (Luma, RenoDX).
static const Opt OPTS[] = {
    // ---------------- Display
    // Fixed render scale = the engine's dynamic resolution pinned to one value (Luma's DLSS reads its viewport).
    // OperationMode must be 2: 1 means "only if GameUserSettings bUseDynamicResolution", which this game leaves
    // off, so 1 silently rendered at 100% (DLAA) whatever the scale. PausingDenied keeps it on in menus/loads;
    // CPUBoundScreenPercentage stops the CPU-bound path from jumping back to 100%. r.ScreenPercentage multiplies with
    // the dynamic fraction and the game writes it itself ("r.ScreenPercentage %s"), so it is pinned to 100.
    { L"Upscale", P_DISPLAY, L"DLSS render scale (Luma)",
      L"Render resolution for Luma's DLSS. DLAA = native. Custom: 33 to 67%, or 100. Luma's DLSS can't use 68-99%.",
      T_RUN, M_LUMA, { 0, 2 }, {
        { L"Game default (dynamic)", "" },
        { L"DLAA (100%)", "r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\nr.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n" },
        { L"Quality (67%)", "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 67\nr.DynamicRes.MaxScreenPercentage 67\nr.DynamicRes.CPUBoundScreenPercentage 67\nr.ScreenPercentage 100\n" },
        { L"Balanced (58%)", "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 58\nr.DynamicRes.MaxScreenPercentage 58\nr.DynamicRes.CPUBoundScreenPercentage 58\nr.ScreenPercentage 100\n" },
        { L"Performance (50%)", "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 50\nr.DynamicRes.MaxScreenPercentage 50\nr.DynamicRes.CPUBoundScreenPercentage 50\nr.ScreenPercentage 100\n" },
        { L"Ultra Performance (33%)", "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 33\nr.DynamicRes.MaxScreenPercentage 33\nr.DynamicRes.CPUBoundScreenPercentage 33\nr.ScreenPercentage 100\n" },
        { L"Custom (box below)", "{SCALE}" } } },
    { L"DLSSPreset", P_DISPLAY, L"DLSS model (Luma)",
      L"Also sets Luma's. Auto: K, M at Performance, L at Ultra Performance. L and M need DLSS 310.5+; newer letters need newer NVIDIA files.",
      T_MOD, M_LUMA, { 0, 1 }, {
        { L"DLL default", "preset 0" },
        { L"Auto (for the render scale)", "preset auto" },
        { L"K (Transformer)", "preset 11" },
        { L"M (Transformer 2)", "preset 13" },
        { L"L (Transformer 2, Ultra Perf.)", "preset 12" },
        { L"J (Transformer)", "preset 10" },
        { L"F (CNN)", "preset 6" },
        { L"E (CNN)", "preset 5" },
        { L"N (newer DLLs)", "preset 14" },
        { L"O (newer DLLs)", "preset 15" } } },
    { L"ResScale", P_DISPLAY, L"Render resolution (no Luma)",
      L"Dynamic resolution blurs the image under load. Native 100% turns it off; fixed values trade sharpness for fps.",
      T_RUN, M_NOLUMA, { 0, 1 }, {
        { L"Game default (dynamic)", "" },
        { L"Native 100% (dynamic off)", "r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\nr.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n" },
        { L"Fixed 85%", "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 85\nr.DynamicRes.MaxScreenPercentage 85\nr.DynamicRes.CPUBoundScreenPercentage 85\nr.ScreenPercentage 100\n" },
        { L"Fixed 75%", "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 75\nr.DynamicRes.MaxScreenPercentage 75\nr.DynamicRes.CPUBoundScreenPercentage 75\nr.ScreenPercentage 100\n" },
        { L"Fixed 67%", "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 67\nr.DynamicRes.MaxScreenPercentage 67\nr.DynamicRes.CPUBoundScreenPercentage 67\nr.ScreenPercentage 100\n" },
        { L"Custom (box below)", "{SCALE}" } } },
    { L"FrameCap", P_DISPLAY, L"Frame rate cap",
      L"Replaces the in-game Frame Rate. The engine maxes out at 120. VRR: 120 for 144 Hz+, 116 for 120 Hz.",
      T_RUN, M_ALL, { 0, 4 }, {
        { L"Use the in-game setting", "" },
        { L"30 fps", "t.MaxFPS 30\n" },
        { L"60 fps", "t.MaxFPS 60\n" },
        { L"90 fps", "t.MaxFPS 90\n" },
        { L"120 fps (max, for 144 Hz+ VRR)", "t.MaxFPS 120\n" },
        { L"116 fps (120 Hz VRR displays)", "t.MaxFPS 116\n" } } },
    { L"VSync", P_DISPLAY, L"V-Sync",
      L"Keep it on, also with G-Sync/FreeSync: with a cap under the refresh rate it stops all tearing. Off = lowest latency.",
      T_RUN, M_ALL, { 0, 2 }, {
        { L"Use the in-game setting", "" },
        { L"Off (lowest latency, tears)", "r.VSync 0\n" },
        { L"On (recommended, with VRR too)", "r.VSync 1\n" } } },
    { L"Tearing", P_DISPLAY, L"DX12 tearing support (VRR)",
      L"Lets DX12 run V-Sync off and VRR properly in borderless. Set at startup.",
      T_START, M_D3D12 | M_OFF, { 0, 1 }, {
        { L"Off (game default)", "" },
        { L"On", "r.D3D12.UseAllowTearing 1\n" } } },
    { L"HDR", P_DISPLAY, L"HDR (Windows)",
      L"On: Windows HDR turns on when you launch from Materia and off when the game closes.",
      T_LOADER, M_ALL, { 0, 1 }, {
        { L"Leave as it is", "Configurator.WindowsHDR=0\n" },
        { L"On at launch (if supported)", "Configurator.WindowsHDR=1\n" } } },
    { L"Fullscreen", P_DISPLAY, L"Fullscreen type",
      L"Exclusive fullscreen (DX11 only) can lower latency, but alt-tab is slower.",
      T_LOADER, M_DX11 | M_OFF, { 0, 0 }, {
        { L"Borderless (game default)", "Features.ExclusiveFullscreen=0\n" },
        { L"Exclusive fullscreen", "Features.ExclusiveFullscreen=1\n" } } },
    { L"Resolution", P_DISPLAY, L"Resolution override",
      L"Locks the resolution at startup, for sizes the menu lacks (5K, ultrawide). Ultrawide needs FF7RemakeFix. Keep the render size at 4096 px or less.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Use the in-game setting", "" },
        { L"2560 x 1440", "once: r.SetRes 2560x1440{MODE}\n" },
        { L"3440 x 1440 (ultrawide)", "once: r.SetRes 3440x1440{MODE}\n" },
        { L"3840 x 1600 (ultrawide)", "once: r.SetRes 3840x1600{MODE}\n" },
        { L"3840 x 2160", "once: r.SetRes 3840x2160{MODE}\n" },
        { L"5120 x 2160 (ultrawide)", "once: r.SetRes 5120x2160{MODE}\n" },
        { L"5120 x 2880 (5K)", "once: r.SetRes 5120x2880{MODE}\n" },
        { L"Custom (box below)", "once: r.SetRes {CUSTOM}{MODE}\n" } } },
    { L"FOV", P_DISPLAY, L"Field of view",
      L"Horizontal FOV in gameplay; cutscenes keep theirs. In-game keys below.",
      T_LOADER, M_ALL, { 0, 4 }, {
        { L"Game default (55)", "FOV.Enabled=0\n" },
        { L"75", "FOV.Enabled=1\nFOV.Value=75\n" },
        { L"80", "FOV.Enabled=1\nFOV.Value=80\n" },
        { L"85", "FOV.Enabled=1\nFOV.Value=85\n" },
        { L"90 (recommended)", "FOV.Enabled=1\nFOV.Value=90\n" },
        { L"95", "FOV.Enabled=1\nFOV.Value=95\n" },
        { L"100", "FOV.Enabled=1\nFOV.Value=100\n" },
        { L"105", "FOV.Enabled=1\nFOV.Value=105\n" },
        { L"110", "FOV.Enabled=1\nFOV.Value=110\n" } } },
    { L"ThreadLag", P_DISPLAY, L"Render thread buffering",
      L"Off removes one frame of input latency; can cost fps when the CPU is the limit.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default (1 frame)", "" },
        { L"Off (lower latency)", "r.OneFrameThreadLag 0\n" } } },
    { L"FrameQueue", P_DISPLAY, L"Frames queued to the GPU",
      L"Frames the CPU prepares ahead. Fewer = lower latency; 1 can cost fps. Set at startup.",
      T_START, M_ALL, { 0, 0 }, {
        { L"Game default (3)", "" },
        { L"2", "RHI.MaximumFrameLatency 2\nD3D12.MaximumFrameLatency 2\n" },
        { L"1 (lowest latency)", "RHI.MaximumFrameLatency 1\nD3D12.MaximumFrameLatency 1\n" } } },
    { L"GTSync", P_DISPLAY, L"Game thread sync",
      L"What the game thread waits for each frame. RHI thread or swap chain lowers latency.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default (render thread)", "" },
        { L"RHI thread", "r.GTSyncType 1\n" },
        { L"Swap chain", "r.GTSyncType 2\n" } } },

    // ---------------- Image
    { L"Sharpen", P_IMAGE, L"Sharpening (no Luma)",
      L"Sharpening after TAA (no Luma). With Luma, use its Sharpness slider.",
      T_RUN, M_NOLUMA, { 0, 2 }, {
        { L"Game default (off)", "" },
        { L"Light (0.3)", "r.Tonemapper.Sharpen 0.3\n" },
        { L"Medium (0.5)", "r.Tonemapper.Sharpen 0.5\n" },
        { L"Strong (1.0)", "r.Tonemapper.Sharpen 1.0\n" } } },
    { L"MotionBlur", P_IMAGE, L"Motion blur",
      L"Reduced keeps light blur on fast turns. Off removes it.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"Reduced", "r.MotionBlur.Amount 0.25\nr.MotionBlur.Max 0.40\n" },
        { L"Off", "r.MotionBlurQuality 0\n" } } },
    { L"ChromAb", P_IMAGE, L"Chromatic aberration",
      L"Color fringing at the screen edges. Off removes it completely.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"Off", "r.SceneColorFringeQuality 0\nr.SceneColorFringe.Max 0\n" } } },
    { L"Vignette", P_IMAGE, L"Vignette",
      L"Darker screen corners. Off removes it completely. Also sets Luma's and RenoDX's slider.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default", "" },
        { L"Off", "ShowFlag.Vignette 0\n" } } },
    { L"Grain", P_IMAGE, L"Grain / dither noise (no Luma)",
      L"Noise that hides banding. Off is cleaner but skies may band. Luma has its own slider.",
      T_RUN, M_NOLUMA, { 0, 0 }, {
        { L"Game default", "" },
        { L"Off", "r.Tonemapper.GrainQuantization 0\n" } } },
    { L"DoF", P_IMAGE, L"Depth of field",
      L"Background blur in cutscenes and close-ups.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default", "" },
        { L"Off", "r.DepthOfFieldQuality 0\n" } } },
    { L"LensFlare", P_IMAGE, L"Lens flares",
      L"Flares from bright lights.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default", "" },
        { L"Off", "r.LensFlareQuality 0\n" } } },
    { L"Bloom", P_IMAGE, L"Bloom",
      L"Glow around bright areas. Also sets Luma's and RenoDX's bloom slider.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default", "" },
        { L"Off", "r.BloomQuality 0\n" } } },
    { L"TAASamples", P_IMAGE, L"Temporal jitter samples",
      L"Jitter samples for TAA and DLSS. 16 gives DLSS a steadier image.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default (8)", "" },
        { L"16", "r.TemporalAASamples 16\n" } } },

    // ---------------- Quality
    { L"GameMenu", P_QUALITY, L"In-game options",
      L"Writes the game's own Graphics options: Borderless, native resolution, High textures and shadows, 120 fps, 10 characters. HDR options are left alone.",
      T_GAME, M_ALL, { 0, 1 }, {
        { L"Leave as they are", "" },
        { L"Set recommended", "" } } },
    { L"Shadows", P_QUALITY, L"Shadow resolution",
      L"Shadow sharpness. 4096 is the engine's cinematic value.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default (2048)", "" },
        { L"4096", "r.Shadow.MaxResolution 4096\nr.Shadow.MaxCSMResolution 4096\n" } } },
    { L"ShadowDist", P_QUALITY, L"Shadow distance",
      L"How far sharp dynamic shadows reach. Higher spreads the same detail over more ground. Costs GPU time.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"1.5x", "r.Shadow.DistanceScale 1.5\n" },
        { L"2x", "r.Shadow.DistanceScale 2\n" } } },
    { L"ShadowDetail", P_QUALITY, L"Small object shadows",
      L"Lets smaller objects cast shadows.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"More", "r.Shadow.RadiusThreshold 0.005\n" },
        { L"Most", "r.Shadow.RadiusThreshold 0.002\n" } } },
    { L"ShadowFar", P_QUALITY, L"Distant shadow detail",
      L"Keeps character and object shadows sharp further away and softens the switch to blurrier ones. Best with Shadow resolution 4096.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"High", "r.Shadow.TexelsPerPixel 2\nr.Shadow.MinResolution 64\nr.Shadow.FadeResolution 32\nr.Shadow.CSM.TransitionScale 2\n" },
        { L"Ultra", "r.Shadow.TexelsPerPixel 3\nr.Shadow.MinResolution 128\nr.Shadow.FadeResolution 16\nr.Shadow.PreShadowResolutionFactor 2\nr.Shadow.CSM.TransitionScale 2\n" } } },
    { L"ViewDist", P_QUALITY, L"View distance",
      L"How far objects and effects are drawn.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"1.5x", "r.ViewDistanceScale 1.5\n" },
        { L"2x", "r.ViewDistanceScale 2\n" },
        { L"3x", "r.ViewDistanceScale 3\n" } } },
    { L"MeshLOD", P_QUALITY, L"Object detail at distance",
      L"Keeps detailed buildings and props longer. Less pop-in.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"High", "r.StaticMeshLODDistanceScale 0.75\n" },
        { L"Ultra", "r.StaticMeshLODDistanceScale 0.5\n" } } },
    { L"CharLOD", P_QUALITY, L"Character detail",
      L"More detailed characters at a distance.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"High", "r.SkeletalMeshLODBias -1\n" },
        { L"Ultra", "r.SkeletalMeshLODBias -2\n" } } },
    { L"FoliageLOD", P_QUALITY, L"Foliage detail",
      L"Detailed plants and grass farther away.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"2x", "foliage.LODDistanceScale 2\n" },
        { L"3x", "foliage.LODDistanceScale 3\n" } } },
    { L"Aniso", P_QUALITY, L"Texture filtering",
      L"Keeps textures sharp at shallow angles. Nearly free.",
      T_RUN, M_ALL, { 0, 2 }, {
        { L"Game default (4x)", "" },
        { L"8x", "r.MaxAnisotropy 8\n" },
        { L"16x", "r.MaxAnisotropy 16\n" } } },
    { L"SSS", P_QUALITY, L"Skin shading",
      L"Softer, more natural skin in close-ups.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"High (full resolution)", "r.SSS.Quality 1\nr.SSS.HalfRes 0\n" } } },
    { L"VolFog", P_QUALITY, L"Volumetric fog resolution",
      L"Fog and light-shaft resolution. High removes blocky edges; Ultra is expensive.",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"High", "r.VolumetricFog.GridPixelSize 8\nr.VolumetricFog.GridSizeZ 128\n" },
        { L"Ultra", "r.VolumetricFog.GridPixelSize 4\nr.VolumetricFog.GridSizeZ 128\n" } } },
    { L"TexBoost", P_QUALITY, L"Texture detail boost",
      L"Loads sharper textures earlier. Needs a large texture pool, or textures flicker.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default", "" },
        { L"1.5x", "r.Streaming.Boost 1.5\n" },
        { L"2x", "r.Streaming.Boost 2\n" } } },

    // ---------------- Performance (stutter and loading)
    { L"Pool", P_PERF, L"Texture streaming pool",
      L"VRAM for streamed textures. Larger = less pop-in. Auto uses about half your VRAM (max 12 GB).",
      T_RUN, M_ALL, { 0, 1 }, {
        { L"Game default", "" },
        { L"Auto (from your VRAM)", "r.Streaming.PoolSize {AUTOPOOL}\n" },
        { L"3 GB", "r.Streaming.PoolSize 3072\n" },
        { L"4 GB", "r.Streaming.PoolSize 4096\n" },
        { L"6 GB", "r.Streaming.PoolSize 6144\n" },
        { L"8 GB", "r.Streaming.PoolSize 8192\n" },
        { L"10 GB", "r.Streaming.PoolSize 10240\n" },
        { L"12 GB", "r.Streaming.PoolSize 12288\n" } } },
    { L"TempMem", P_PERF, L"Streaming upload memory",
      L"Memory for uploading textures (game: 50 MB). 1000-2000 MB streams more smoothly.",
      T_RUN, M_ALL, { 0, 2 }, {
        { L"Game default (50 MB)", "" },
        { L"500 MB", "r.Streaming.MaxTempMemoryAllowed 500\n" },
        { L"1000 MB", "r.Streaming.MaxTempMemoryAllowed 1000\n" },
        { L"2000 MB", "r.Streaming.MaxTempMemoryAllowed 2000\n" } } },
    { L"UploadPacing", P_PERF, L"Texture upload pacing",
      L"Spreads texture uploads over frames. Fewer streaming hitches; Strong may add pop-in.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Off (game default)", "" },
        { L"Balanced", "r.Streaming.AmortizeCPUToGPUCopy 1\nr.Streaming.MaxNumTexturesToStreamPerFrame 3\n" },
        { L"Strong", "r.Streaming.AmortizeCPUToGPUCopy 1\nr.Streaming.MaxNumTexturesToStreamPerFrame 3\nr.Streaming.NumStaticComponentsProcessedPerFrame 3\n" } } },
    { L"Streaming", P_PERF, L"Level streaming time budget",
      L"Time per frame for loading level pieces. Smoother = fewer hitches, slower pop-in.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default", "" },
        { L"Smoother frames", "s.AsyncLoadingTimeLimit 2\ns.PriorityAsyncLoadingExtraTime 10\ns.LevelStreamingActorsUpdateTimeLimit 2\n"
                              "s.LevelStreamingComponentsRegistrationGranularity 5\ns.UnregisterComponentsTimeLimit 0.5\n" },
        { L"Faster loading", "s.AsyncLoadingTimeLimit 10\ns.PriorityAsyncLoadingExtraTime 40\ns.LevelStreamingActorsUpdateTimeLimit 10\n"
                             "s.LevelStreamingComponentsRegistrationGranularity 20\ns.UnregisterComponentsTimeLimit 2\n" } } },
    { L"ShaderLoad", P_PERF, L"Create shaders while loading",
      L"Builds shaders while a level loads, not on first use. Fewer hitches (mostly DX11), longer loads.",
      T_START, M_ALL, { 0, 0 }, {
        { L"Off (game default)", "" },
        { L"On", "r.CreateShadersOnLoad 1\n" } } },
    { L"PSOCache", P_PERF, L"D3D12 pipeline disk cache",
      L"Experimental: keeps DX12 pipelines on disk. Turn off if you see crashes or glitches.",
      T_START, M_D3D12, { 0, 0 }, {
        { L"Off (game default)", "" },
        { L"On (experimental)", "D3D12.PSO.DiskCache 1\nD3D12.PSO.DriverOptimizedDiskCache 1\n" } } },
    { L"ALT", P_PERF, L"Async loading thread",
      L"Experimental: loads packages on their own thread. Can cut hitches, or crash. Turn off if anything breaks.",
      T_START, M_ALL, { 0, 0 }, {
        { L"Off (game default)", "" },
        { L"On (experimental)", "[/Script/Engine.StreamingSettings]s.AsyncLoadingThreadEnabled True\n" } } },
    { L"Precache", P_PERF, L"Pak precache speed (advanced)",
      L"s.MaxIncomingRequestsToStall. Effect unproven; presets leave it alone.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Game default (100)", "" },
        { L"1 (earlier proxy value)", "s.MaxIncomingRequestsToStall 1\n" } } },
    { L"Background", P_PERF, L"When alt-tabbed",
      L"Pause rendering lets the GPU rest while alt-tabbed.",
      T_RUN, M_ALL, { 0, 0 }, {
        { L"Keep running (game default)", "" },
        { L"Pause rendering", "t.IdleWhenNotForeground 1\n" } } },

    // ---------------- Fixes (loader features)
    { L"DevConsole", P_FIXES, L"Developer console (~ key)",
      L"Unreal's console (~ key), e.g. stat fps.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"On", "Features.DevConsole=1\n" },
        { L"Off", "Features.DevConsole=0\n" } } },
    { L"ConsoleInput", P_FIXES, L"Freeze game controls in console",
      L"Your character stays still while you type in the console.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"On", "Features.ConsoleBlocksInput=1\n" },
        { L"Off", "Features.ConsoleBlocksInput=0\n" } } },
    { L"LooseFiles", P_FIXES, L"Engine.ini support",
      L"Lets the game read Engine.ini and loose files. Needed for Materia's Engine.ini settings.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"On", "Features.LooseFiles=1\n" },
        { L"Off", "Features.LooseFiles=0\n" } } },
    { L"KeepRes", P_FIXES, L"Keep Engine.ini resolution",
      L"Stops the game from replacing an r.SetRes from Engine.ini.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"On", "Features.KeepIniResolution=1\n" },
        { L"Off", "Features.KeepIniResolution=0\n" } } },
    { L"FpsPrio", P_FIXES, L"Frame cap override fix",
      L"Makes the game's frame-rate menu lose to Materia's cap. Keep it on.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"On", "Features.MaxFPSIniPriority=1\n" },
        { L"Off", "Features.MaxFPSIniPriority=0\n" } } },
    { L"ExitGuard", P_FIXES, L"Exit fix",
      L"Ends the game process if it keeps running after you quit.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"On (3 s)", "Features.ExitGuard=1\nAdvanced.ExitGuardSeconds=3\n" },
        { L"On (5 s)", "Features.ExitGuard=1\nAdvanced.ExitGuardSeconds=5\n" },
        { L"On (10 s)", "Features.ExitGuard=1\nAdvanced.ExitGuardSeconds=10\n" },
        { L"Off", "Features.ExitGuard=0\n" } } },
    { L"CpuPrio", P_FIXES, L"Game process priority",
      L"Above normal gives the game a small edge. High can starve audio and capture apps.",
      T_LOADER, M_ALL, { 0, 1 }, {
        { L"Normal", "Performance.ProcessPriority=Normal\n" },
        { L"Above normal", "Performance.ProcessPriority=AboveNormal\n" },
        { L"High", "Performance.ProcessPriority=High\n" } } },
    { L"CCD", P_FIXES, L"Ryzen X3D cache affinity",
      L"On 7900X3D/7950X3D/9900X3D/9950X3D, keeps the game on the V-Cache cores. No effect elsewhere.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"Auto", "Performance.CacheCCDAffinity=Auto\n" },
        { L"Off", "Performance.CacheCCDAffinity=Off\n" } } },
    { L"Payload", P_FIXES, L"Use Materia's graphics settings",
      L"Off skips every CVar file, to compare against the plain game.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"On", "Features.CVarPayload=1\n" },
        { L"Off", "Features.CVarPayload=0\n" } } },
    { L"Fallbacks", P_FIXES, L"After a game update",
      L"Experimental. Until Materia is updated, backup patterns can find game code that a game update moved.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"Exact matches only", "Advanced.Fallbacks=0\n" },
        { L"Backup patterns (experimental)", "Advanced.Fallbacks=1\n" } } },
    { L"OwnMenu", P_FIXES, L"Materia menu in game (experimental)",
      L"Experimental. Opens Materia's settings in game with a key, no ReShade needed.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"Off", "Features.OwnMenu=0\n" },
        { L"On (experimental)", "Features.OwnMenu=1\n" } } },
    { L"OwnMenuKey", P_FIXES, L"Menu key",
      L"Opens and closes Materia's menu in game. Luma uses Insert, ReShade uses Home.",
      T_LOADER, M_ALL, { 0, 0 }, {
        { L"End", "Features.OwnMenuKey=End\n" },
        { L"Delete", "Features.OwnMenuKey=Delete\n" },
        { L"Page Down", "Features.OwnMenuKey=PageDown\n" },
        { L"Pause", "Features.OwnMenuKey=Pause\n" },
        { L"Scroll Lock", "Features.OwnMenuKey=ScrollLock\n" } } },
};
static const int OPT_COUNT = (int)(sizeof(OPTS) / sizeof(OPTS[0]));
static_assert(sizeof(OPTS) / sizeof(OPTS[0]) <= 64, "raise the per-option arrays");
static inline int nchoices(int i) { int n = 0; while (n < (int)(sizeof(OPTS[i].ch) / sizeof(OPTS[i].ch[0])) && OPTS[i].ch[n].label) ++n; return n; }
static inline int opt_index(const wchar_t* key) { for (int i = 0; i < OPT_COUNT; ++i) if (wcscmp(OPTS[i].key, key) == 0) return i; return -1; }
// "Quality (67%)" -> "Quality": matches a choice whose bracketed part changed in a later version.
static inline std::wstring label_stem(const std::wstring& l) { size_t p = l.find(L" ("); return p == std::wstring::npos ? l : l.substr(0, p); }
// Choice of option i stored as v (its label, the label's stem or a number); -1 when unknown.
static inline int choice_of(int i, const std::wstring& v) {
    if (v.empty()) return -1;
    const int n = nchoices(i);
    for (int c = 0; c < n; ++c) if (!_wcsicmp(v.c_str(), OPTS[i].ch[c].label)) return c;
    for (int c = 0; c < n; ++c) if (!_wcsicmp(label_stem(v).c_str(), label_stem(OPTS[i].ch[c].label).c_str())) return c;
    const int k = v.find_first_not_of(L"0123456789") == std::wstring::npos ? _wtoi(v.c_str()) : -1;
    return k < n ? k : -1;
}
// {AUTOPOOL}: texture pool in MB for that much VRAM; 0 when unknown.
static inline unsigned auto_pool(unsigned long long vram_mb) {
    if (!vram_mb) return 0;
    unsigned long long a = vram_mb * 5 / 10, b = vram_mb > 3584 ? vram_mb - 3584 : 1024, p = a < b ? a : b;
    if (p > 12288) p = 12288;
    if (p < 1536) p = 1536;
    return (unsigned)(p / 256 * 256);
}
// {SCALE}: a fixed render scale of sc percent.
static inline std::string scale_lines(int sc) {
    const std::string s = std::to_string(sc);
    if (sc == 100) return "r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\nr.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n";
    return "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage " + s + "\nr.DynamicRes.MaxScreenPercentage " + s +
           "\nr.DynamicRes.CPUBoundScreenPercentage " + s + "\nr.ScreenPercentage 100\n";
}

// folder: whose ReShade settings the mode uses (the two Luma modes share them).
struct StackDef { const wchar_t* id; const wchar_t* label; const wchar_t* desc; const wchar_t* folder; const wchar_t* mode; };
[[maybe_unused]] static const StackDef STACKS[ST_COUNT] = {
    { L"DX11", L"DX11 + Luma",
      L"DLSS, FSR or XeSS upscaling, frame gen and HDR.",
      L"DX11", L"DX11" },
    { L"DX12", L"DX12 + Async Shader Compile",
      L"Fewer stutters. HDR, DLAA and DLSS 5 via RenoDX.",
      L"DX12", L"DX12" },
    { L"DX12N", L"DX12, no mods",
      L"Plain DX12 with Materia's settings.",
      nullptr, L"DX12" },
    { L"OFF", L"Game default",
      L"The loader leaves the renderer alone.",
      nullptr, L"Off" },
    { L"LumaDX12", L"DX12 + Luma (experimental)",
      L"The same Luma in DX12. DX11 is better tested.",
      L"DX11", L"DX12" },
};
[[maybe_unused]] static const int STACK_MASK[ST_COUNT] = { M_DX11, M_DX12, M_DX12N, M_OFF, M_LUMA12 };

