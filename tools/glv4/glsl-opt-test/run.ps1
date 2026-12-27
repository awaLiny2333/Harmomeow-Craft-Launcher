# 仅宿主 C 回归；不访问设备或构建应用。要求可用的 Clang 和宿主 C 运行库。
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$test = Join-Path $PSScriptRoot 'meowglslopt_test.c'
$impl = Join-Path $root 'libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglslopt.c'
$inc = Join-Path $root 'libs/meowcraftlib/src/main/cpp/meowcraftbridge'
$exe = Join-Path ([IO.Path]::GetTempPath()) (([IO.Path]::GetRandomFileName()) + '.exe')
try {
    clang -std=c11 -Wall -Wextra -Werror -O2 -I $inc $test $impl -o $exe
    if ($LASTEXITCODE) { throw '编译失败: meowglslopt_test' }
    & $exe
    if ($LASTEXITCODE) { throw '回归失败: meowglslopt_test' }
} finally {
    if (Test-Path -LiteralPath $exe) { Remove-Item -LiteralPath $exe }
}
