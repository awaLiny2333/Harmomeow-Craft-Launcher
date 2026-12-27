# 仅宿主 C 回归；不访问设备或构建应用。要求 PowerShell 7、可用的 Clang 和宿主 C 运行库。
$ErrorActionPreference = 'Stop'
$src = Join-Path $PSScriptRoot 'meowglquads_test.c'
$exe = Join-Path ([IO.Path]::GetTempPath()) (([IO.Path]::GetRandomFileName()) + '.exe')
try {
    foreach ($platform in 'host', 'arm64', 'ohos', 'ohos-arm64') {
        $flags = @('-U__OHOS__', '-U__aarch64__')
        if ($platform -in 'arm64', 'ohos-arm64') { $flags += '-D__aarch64__=1' }
        if ($platform -in 'ohos', 'ohos-arm64') { $flags += '-D__OHOS__=1' }
        $expect = if ($platform -eq 'ohos-arm64') { 'on' } else { 'off' }
        clang -std=c11 -Wall -Wextra -Werror -O2 -DNDEBUG -D_CRT_SECURE_NO_WARNINGS @flags $src -o $exe
        if ($LASTEXITCODE) { throw "编译失败: $platform" }
        Write-Host "$platform -> $expect"
        & $exe $expect
        if ($LASTEXITCODE) { throw "回归失败: $platform" }
    }
    # perf 钩子集成模式：同一 ohos-arm64 目标，用最小 perf 桩断言 QUADS→perf 顺序/抑制。
    $perfFlags = @('-U__OHOS__', '-U__aarch64__', '-D__aarch64__=1', '-D__OHOS__=1', '-DMEOW_PERF_HOOKS')
    clang -std=c11 -Wall -Wextra -Werror -O2 -DNDEBUG -D_CRT_SECURE_NO_WARNINGS @perfFlags $src -o $exe
    if ($LASTEXITCODE) { throw '编译失败: ohos-arm64+perf' }
    Write-Host 'ohos-arm64+perf -> on'
    & $exe on
    if ($LASTEXITCODE) { throw '回归失败: ohos-arm64+perf' }
} finally {
    if (Test-Path -LiteralPath $exe) { Remove-Item -LiteralPath $exe }
}
