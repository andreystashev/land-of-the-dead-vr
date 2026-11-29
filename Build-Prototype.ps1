param(
    [string]$Toolchain = $env:LLVM_MINGW_ROOT,
    [string]$OutputDirectory = 'build'
)

$ErrorActionPreference = 'Stop'
$p = $PSScriptRoot
if (-not $Toolchain) { throw 'Set LLVM_MINGW_ROOT or pass -Toolchain with the extracted LLVM-MinGW directory.' }
$bin = Join-Path (Resolve-Path -LiteralPath $Toolchain) 'bin'
$output = if ([IO.Path]::IsPathRooted($OutputDirectory)) { $OutputDirectory } else { Join-Path $p $OutputDirectory }
$output = [IO.Path]::GetFullPath($output)
if ($output -eq [IO.Path]::GetFullPath($p)) { throw 'Choose a build directory outside the source root.' }
$objectsDir = Join-Path $output 'obj'
$testDir = Join-Path $output 'tests'
New-Item -ItemType Directory -Force -Path $objectsDir, $testDir | Out-Null

$cc=Join-Path $bin 'i686-w64-mingw32-clang.exe'
$cxx=Join-Path $bin 'i686-w64-mingw32-clang++.exe'
$cxx64=Join-Path $bin 'x86_64-w64-mingw32-clang++.exe'
$min=Join-Path $p 'vendor\minhook'
$objects=@()
foreach($src in @('buffer.c','hook.c','trampoline.c','hde\hde32.c')) {
 $obj=Join-Path $objectsDir (([IO.Path]::GetFileNameWithoutExtension($src))+'.o')
 & $cc -O2 -c (Join-Path "$min\src" $src) -o $obj
 if($LASTEXITCODE){throw "Compile failed: $src"}; $objects += $obj
}
foreach($src in @('probe','ffvr_capture','ffvr_native_camera','lotd_weapon','lotd_diagnostics','lotd_rig','lotd_video','lotd_inventory','lotd_test_driver')) {
 $obj=Join-Path $objectsDir ($src+'.o')
 & $cxx -std=c++17 -O2 -Wall -Wextra -Werror -I "$min\include" -c "$p\src\$src.cpp" -o $obj
 if($LASTEXITCODE){throw "Compile failed: $src"};$objects += $obj
}
& $cxx -shared -static @objects "$p\src\probe.def" -o "$output\LOTDVRProbe.dll" -luser32
if($LASTEXITCODE){throw 'Probe link failed'}
& $cxx -std=c++17 -O2 -Wall -Wextra -Werror -static -municode "$p\src\launcher.cpp" -o "$output\LOTDVRLauncher.exe"
if($LASTEXITCODE){throw 'Launcher build failed'}
& $cxx64 -std=c++17 -O2 -Wall -Wextra -Werror -Wno-missing-field-initializers -static -municode -I "$p\vendor" -I "$p\vendor\vr-mod-shared\include" "$p\src\ffvr_host.cpp" "$p\src\ffvr_hands_renderer.cpp" "$p\src\ffvr_upscale.cpp" -o "$output\LOTDVRHost.exe" -ld3d11 -ldxgi -luser32
if($LASTEXITCODE){throw 'Host build failed'}
& $cxx64 -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -mwindows -I "$p\vendor\vr-mod-shared\include" "$p\src\lotd_shared_settings.cpp" -o "$output\LOTDVRSettings.exe" -lcomctl32 -lcomdlg32 -lshell32 -lole32 -lgdi32 -luser32 -ladvapi32 -ldwmapi -luxtheme -lbcrypt
if($LASTEXITCODE){throw 'Settings build failed'}
$logicTests = @('camera_test','input_test','level_watcher_test','weapon_math_test','pointer_test','rig_math_test','pose_frame_test','control_regression_test','fist_motion_test','comfort_test','clarity_test','native_melee_test','resolution_policy_test','radial_input_test','tool_scale_test','pose_handoff_test','scale_anatomy_test')
foreach($test in $logicTests) {
 $src="$p\tests\$test.cpp"; $out="$testDir\$test.exe"
 if($test -eq 'camera_test') { & $cxx -std=c++17 -O2 -Wall -Wextra -Werror -static $src -o $out }
 else { & $cxx -std=c++17 -O2 -Wall -Wextra -Werror -static $src -o $out -luser32 }
 if($LASTEXITCODE){throw "Test build failed: $test"}
 if($test -eq 'input_test'){ & $out "$p\profiles\lotdvr.ini" }else{ & $out }
 if($LASTEXITCODE){throw "Test failed: $test"}
}

$upscaleTest = Join-Path $testDir 'upscale_test.exe'
& $cxx64 -std=c++17 -O2 -Wall -Wextra -Werror -static -municode "$p\tests\upscale_test.cpp" "$p\src\ffvr_upscale.cpp" -o $upscaleTest -ld3d11 -ldxgi
if ($LASTEXITCODE) { throw 'Upscale test build failed.' }
& $upscaleTest "$p\shaders\upscale.hlsl"
if ($LASTEXITCODE) { throw 'Upscale test failed.' }

$runtimeFiles = @('scripts\Start-VR.cmd', 'scripts\Start-VR.ps1', 'scripts\VR-Settings.cmd', 'vendor\openxr_loader.dll')
foreach ($file in $runtimeFiles) { Copy-Item -LiteralPath (Join-Path $p $file) -Destination $output }
Copy-Item -LiteralPath "$p\shaders" -Destination $output -Recurse -Force
Copy-Item -LiteralPath "$p\LICENSE", "$p\THIRD_PARTY_NOTICES.md" -Destination $output
$dependencyLicenses = @{
    'MINHOOK-LICENSE.txt' = 'vendor\minhook\LICENSE.txt'
    'OPENXR-LICENSE.txt' = 'vendor\OPENXR-LICENSE'
    'JSONCPP-LICENSE.txt' = 'vendor\JSONCPP-LICENSE'
    'VR-MOD-SHARED-LICENSE.txt' = 'vendor\vr-mod-shared\LICENSE'
}
foreach ($name in $dependencyLicenses.Keys) {
    Copy-Item -LiteralPath (Join-Path $p $dependencyLicenses[$name]) -Destination (Join-Path $output $name)
}
Copy-Item -LiteralPath "$p\licenses" -Destination $output -Recurse -Force
if (-not (Test-Path -LiteralPath "$output\lotdvr.ini")) {
    $previousProfile = Join-Path $output 'ffvr.ini'
    $profile = if (Test-Path -LiteralPath $previousProfile -PathType Leaf) {
        $previousProfile
    } else {
        Join-Path $p 'profiles\lotdvr.ini'
    }
    Copy-Item -LiteralPath $profile -Destination "$output\lotdvr.ini"
}
Write-Host "Development build, $($logicTests.Count) logic tests and the offscreen D3D11 test completed in $output"
