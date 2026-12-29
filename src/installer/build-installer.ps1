#Requires -Version 7.0
<#
.SYNOPSIS
  生成寒淋输入法离线安装包。
.DESCRIPTION
  使用 build-hanlin.ps1 的 x64 主进程、双架构 TSF 和 librime DLL。
  从仓库中的万象全拼配置编译随包词库。
  -SkipCompile 完成暂存和词库编译后退出。
#>
[CmdletBinding()]
param(
    [switch]$SkipCompile,
    [string]$BuildRoot = (Join-Path ([IO.Path]::GetTempPath()) 'HanLin-build\IME\output'),
    [string]$RimeSourceDir,
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+$')] [string]$Version,
    [string]$OutputDir = (Join-Path $PSScriptRoot 'output')
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$src = Split-Path $root -Parent
$repo = Split-Path $src -Parent
$publicConfig = (Get-Item -LiteralPath (Join-Path $repo 'rime-config')).FullName
$config = if ($RimeSourceDir) { (Get-Item -LiteralPath $RimeSourceDir).FullName } else { $publicConfig }
if ($config -ine $publicConfig -or (Get-Item -LiteralPath $publicConfig -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
    throw '安装包只使用仓库的公开 rime-config。用户词库和配置通过应用内同步恢复。'
}
$publicPhrases = Join-Path $config 'custom_phrase.txt'
if (Get-Content -LiteralPath $publicPhrases -Encoding utf8 | Where-Object { $_ -match '^\s*[^#;\s]' } | Select-Object -First 1) {
    throw '公开短语模板只能包含注释和空行。请将个人短语保留在用户目录。'
}
$installer = Join-Path $root 'HanLin.iss'
. (Join-Path $src 'build-support\HanLinBuild.ps1')
$packageVersion = if ($Version) { $Version } else { Get-HanLinVersion $installer }
$packageName = "HanLin-Setup-$packageVersion.exe"
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)
$stageRoot = if ($PSBoundParameters.ContainsKey('OutputDir')) { $output } else {
    Join-Path ([IO.Path]::GetTempPath()) 'HanLin-build\IME\installer'
}
$stage = Join-Path $stageRoot ('stage-' + [guid]::NewGuid().ToString('N').Substring(0,8))
$payload = Join-Path $stage 'payload'
$data = Join-Path $payload 'data'
$preset = Join-Path $data 'preset'
$compiledProfile = Join-Path $stage 'compile-profile'

$manifestFile = Join-Path $BuildRoot 'HanLinBuild.json'
if (-not (Test-Path -LiteralPath $manifestFile -PathType Leaf)) {
    throw '找不到 HanLinBuild.json，请先用 build-hanlin.ps1 生成此构建目录。'
}
$manifest = Get-Content -LiteralPath $manifestFile -Raw | ConvertFrom-Json -AsHashtable
if ($manifest.version -cne $packageVersion -or $manifest.sourceFingerprint -cne (Get-HanLinSourceFingerprint $src)) {
    throw '构建记录与当前前端源码或版本不同，请重新运行 build-hanlin.ps1。'
}

if (!$manifest.engine) { throw '请使用带引擎清单的构建重新打包。' }
$null = Assert-HanLinEngine (Join-Path $BuildRoot 'hanlin-tip-x64\rime.dll') $src $manifest.engine

# Never stage a local Rime profile. Its schema files may look like release inputs.
$privateName = '\.userdb(?:\.|$)|^(?:installation\.yaml|user\.yaml|stats\.log|hanlin-word-backups|sync|build|sogou_phrases\.txt)$|^\.hanlin-'
$privateSource = Get-ChildItem -LiteralPath $config -Recurse -Force | Where-Object {
    $_.Name -match $privateName -or ($_.Attributes -band [IO.FileAttributes]::ReparsePoint)
} | Select-Object -First 1
if ($privateSource) {
    throw "万象构建源包含运行数据或链接：$($privateSource.Name)"
}

function Copy-PayloadFile([string]$Source, [string]$Target) {
    New-Item -ItemType Directory -Path (Split-Path $Target -Parent) -Force | Out-Null
    Copy-Item -LiteralPath $Source -Destination $Target -Force
}

foreach ($artifact in (Get-HanLinBuildArtifacts).GetEnumerator()) {
    $target = Join-Path $payload $artifact.Key
    Copy-PayloadFile (Join-Path $BuildRoot $artifact.Value) $target
    if ((Get-FileHash -LiteralPath $target).Hash -cne $manifest.artifacts[$artifact.Key]) {
        throw "$($artifact.Key) 的哈希与构建记录不同，请重新运行 build-hanlin.ps1。"
    }
    if ($artifact.Key -match '\.(?:exe|dll)$' -and $artifact.Key -ne 'rime.dll' -and
        [Diagnostics.FileVersionInfo]::GetVersionInfo($target).ProductVersion -cne $packageVersion) {
        throw "$($artifact.Key) 的产品版本与安装包版本不同。"
    }
}
Copy-PayloadFile (Join-Path $root 'Migrate-HanLinUserData.ps1') (Join-Path $payload 'Migrate-HanLinUserData.ps1')
Copy-PayloadFile (Join-Path $src 'Sync-HanLin.ps1') (Join-Path $payload 'Sync-HanLin.ps1')
New-Item -ItemType Directory -Path $data,$preset -Force | Out-Null
$requiredSchemas = 'wanxiang.schema.yaml','wanxiang_reverse.schema.yaml'
$resources = @($requiredSchemas) + @(
    'default.yaml','hanlin.yaml','wanxiang.dict.yaml','wanxiang_reverse.dict.yaml',
    'wanxiang_algebra.yaml','wanxiang_symbols.yaml','zh-hans-t-essay-bgc.gram',
    'lua\keypad_input.lua','lua\custom_phrase_case.lua',
    'lua\short_prefix_filter.lua','lua\lowercase_candidate_filter.lua','lua\dedupe_filter.lua',
    'lua\hanlin_candidate_rules.lua'
)
foreach ($name in $resources) {
    Copy-PayloadFile (Join-Path $config $name) (Join-Path $data $name)
}
$mixedTokens = Join-Path $data 'mixed_tokens.dict.yaml'
& (Join-Path $src 'build-support\gen-mixed-tokens.ps1') -CustomPhrase $publicPhrases -Out $mixedTokens
$expected = [IO.File]::ReadAllText((Join-Path $config 'mixed_tokens.dict.yaml')).Replace("`r`n", "`n")
if ([IO.File]::ReadAllText($mixedTokens).Replace("`r`n", "`n") -cne $expected) {
    throw 'mixed_tokens.dict.yaml 与英文白名单生成结果不同，请运行 gen-mixed-tokens.ps1 更新。'
}
foreach ($name in 'zi','jichu','cuoyin','duoyin','diming','mingren','yiren') {
    $file = "dicts\$name.dict.yaml"
    Copy-PayloadFile (Join-Path $config $file) (Join-Path $data $file)
}
foreach ($folder in 'lua\wanxiang','lua\data','opencc') {
    $origin = Join-Path $config $folder
    foreach ($item in Get-ChildItem -LiteralPath $origin -Recurse -File) {
        if ($item.Name -notmatch '\.(?:lua|json|txt|ocd2|bin)$') { continue }
        $relative = [IO.Path]::GetRelativePath($origin, $item.FullName)
        Copy-PayloadFile $item.FullName (Join-Path (Join-Path $data $folder) $relative)
    }
}
foreach ($name in 'default.custom.yaml','wanxiang.custom.yaml','custom_phrase.txt','hanlin.custom.yaml') {
    Copy-PayloadFile (Join-Path $config $name) (Join-Path $preset $name)
}
Copy-PayloadFile (Join-Path $src 'LICENSE.txt') (Join-Path $payload 'licenses\Weasel.txt')
Copy-PayloadFile (Join-Path $repo 'reference\librime-reference\LICENSE') (Join-Path $payload 'licenses\librime.txt')
Copy-PayloadFile (Join-Path $repo 'LICENSE') (Join-Path $payload 'licenses\GPL-3.0.txt')
foreach ($name in 'wanxiang-CC-BY-4.0.txt','octagram-LGPL-3.0.txt','engine-plugins.txt') {
    Copy-PayloadFile (Join-Path $repo "rime-config\licenses\$name") (Join-Path $payload "licenses\$name")
}

# Revision follows the source inputs, not librime's generated build metadata.
$dataFiles = @((Get-ChildItem -LiteralPath $data -Recurse -Force -File).FullName; (Join-Path $payload 'rime.dll'))
$revision = Get-HanLinContentFingerprint $payload $dataFiles
# Leave a fractional second so librime's file clock conversion cannot round
# an exact boundary down to the adjacent second in generated schema metadata.
$packageTime = [datetime]::new(2000, 1, 1, 0, 0, 0, [DateTimeKind]::Utc).AddMilliseconds(500)
foreach ($file in Get-ChildItem -LiteralPath $data -Recurse -Force -File) {
    $file.LastWriteTimeUtc = $packageTime
}

$start = [Diagnostics.ProcessStartInfo]::new((Join-Path $payload 'HanLinHost.exe'))
$start.UseShellExecute = $false
$start.CreateNoWindow = $true
foreach ($argument in '--compile-package-data', $compiledProfile) { $start.ArgumentList.Add($argument) }
$deploy = [Diagnostics.Process]::Start($start)
try {
    $deploy.WaitForExit()
    $deployExit = $deploy.ExitCode
} finally {
    $deploy.Dispose()
}
if ($deployExit -ne 0) { throw "安装包词库编译失败，退出码 $deployExit。" }
Copy-Item -LiteralPath (Join-Path $compiledProfile 'build') -Destination (Join-Path $data 'build') -Recurse

foreach ($folder in $data, (Join-Path $data 'build')) {
    $schemas = @(Get-ChildItem -LiteralPath $folder -Filter '*.schema.yaml' -File | Select-Object -ExpandProperty Name)
    if (Compare-Object $requiredSchemas $schemas) {
        throw "寒淋方案或其依赖清单异常：$folder"
    }
}
foreach ($name in 'default.yaml','wanxiang.schema.yaml','wanxiang.table.bin','wanxiang.prism.bin','wanxiang.correction.bin',
    'wanxiang_reverse.table.bin','wanxiang_reverse.reverse.bin','hanlin.yaml') {
    if ((Get-Item -LiteralPath (Join-Path $data "build\$name")).Length -eq 0) { throw "安装包缺少编译产物 $name。" }
}
$private = @(Get-ChildItem -LiteralPath $payload -Recurse -Force | Where-Object {
    $_.Name -ne 'build' -and $_.Name -match $privateName
})
if ($private) { throw "安装包混入用户数据 $($private[0].Name)。" }
$localSkin = @(Get-ChildItem -LiteralPath $payload -Recurse -Force | Where-Object {
    $_.Name -match '^(?:skin|skin\.ini)$|\.ssf$'
})
if ($localSkin) { throw "安装包混入本机皮肤资源 $($localSkin[0].Name)。" }
[IO.File]::WriteAllText((Join-Path $data 'hanlin-data.revision'), $revision)
foreach ($file in Get-ChildItem -LiteralPath $payload -Recurse -Force -File) {
    $file.LastWriteTimeUtc = $packageTime
}
"安装包载荷 $payload"
if ($SkipCompile) { return }

$iscc = (Get-Command ISCC.exe -CommandType Application -ErrorAction SilentlyContinue).Source
if (-not $iscc) {
    $programFiles32 = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
    $candidates = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
                    "$programFiles32\Inno Setup 6\ISCC.exe",
                    "$env:ProgramFiles\Inno Setup 6\ISCC.exe")
    $iscc = $candidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
}
if (-not $iscc) { throw '找不到 ISCC.exe，请先安装 Inno Setup 6.6 或更新版本。' }

[void][IO.Directory]::CreateDirectory($output)
& $iscc "/DPayloadDir=$payload" "/DMyAppVersion=$packageVersion" "/O$output" $installer
if ($LASTEXITCODE -ne 0) { throw "安装包编译失败，退出码 $LASTEXITCODE。" }
$package = Get-Item -LiteralPath (Join-Path $output $packageName)
if (-not $package.Length) { throw '安装包为空。' }
$package.FullName
