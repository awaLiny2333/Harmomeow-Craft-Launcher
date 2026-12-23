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
} finally {
    if (Test-Path -LiteralPath $exe) { Remove-Item -LiteralPath $exe }
}
