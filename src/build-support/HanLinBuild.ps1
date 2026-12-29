function Get-HanLinVersion([string]$Installer) {
    $line = Select-String -LiteralPath $Installer -Pattern '^#define MyAppVersion "([0-9]+\.[0-9]+\.[0-9]+)"$'
    if (-not $line) { throw "Missing MyAppVersion in $Installer" }
    $line.Matches[0].Groups[1].Value
}

function Get-HanLinContentFingerprint([string]$Root, [string[]]$Files) {
    $relativePaths = [string[]]@(foreach ($file in $Files) {
        [IO.Path]::GetRelativePath($Root, $file).Replace('\', '/')
    })
    [Array]::Sort($relativePaths, [StringComparer]::Ordinal)
    $entries = foreach ($relative in $relativePaths) {
        $hash = (Get-FileHash -LiteralPath (Join-Path $Root $relative) -Algorithm SHA256).Hash
        "$hash $relative"
    }
    $sha256 = [Security.Cryptography.SHA256]::Create()
    try {
        [BitConverter]::ToString($sha256.ComputeHash([Text.Encoding]::UTF8.GetBytes($entries -join "`n"))).Replace('-', '')
    } finally {
        $sha256.Dispose()
    }
}

function Get-HanLinSourceFingerprint([string]$SourceRoot) {
    $repo = Split-Path -Parent $SourceRoot
    $files = @(
        Get-ChildItem -LiteralPath (Join-Path $SourceRoot HanLin),(Join-Path $SourceRoot include),(Join-Path $SourceRoot WeaselUI) -File -Recurse | Select-Object -ExpandProperty FullName
        # A clean checkout does not contain this optional generated directory.
        $optionalHeaders = Join-Path $repo 'reference\librime-reference\include'
        if (Test-Path -LiteralPath $optionalHeaders -PathType Container) {
            Get-ChildItem -LiteralPath $optionalHeaders -File -Recurse | Select-Object -ExpandProperty FullName
        }
        Join-Path $SourceRoot 'build-hanlin.ps1'
        Join-Path $SourceRoot 'build-support\Find-Toolchain.ps1'
        Join-Path $SourceRoot 'build-support\HanLinBuild.ps1'
        Join-Path $SourceRoot 'installer\HanLin.iss'
        Join-Path $repo 'reference\librime-reference\src\rime_api.h'
    )
    Get-HanLinContentFingerprint $repo $files
}

function Get-HanLinSourceSetFingerprint([string]$Root, [IO.FileInfo[]]$Files) {
    # A checkout can use CRLF while a release archive uses LF.
    if (!$Files.Count) { throw '缺少引擎构建源码。' }
    $entries = [Collections.Generic.List[string]]::new()
    foreach ($file in $Files) {
        $name = [IO.Path]::GetRelativePath($Root, $file.FullName).Replace('\','/')
        $content = [IO.File]::ReadAllText($file.FullName).Replace([Environment]::NewLine, [string][char]10)
        $digest = [Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($content))
        $entries.Add([Convert]::ToHexString($digest) + ' ' + $name)
    }
    $entries.Sort([StringComparer]::Ordinal)
    $bytes = [Text.Encoding]::UTF8.GetBytes([string]::Join([char]10, $entries))
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
}

function Get-HanLinEngineSourceFingerprint([string]$Root) {
    $inputs = @(
        Get-ChildItem -LiteralPath (Join-Path $Root src),(Join-Path $Root cmake) -Recurse -File
        Get-Item -LiteralPath (Join-Path $Root CMakeLists.txt)
        Get-ChildItem -LiteralPath (Join-Path $Root plugins) -File
    )
    Get-HanLinSourceSetFingerprint $Root $inputs
}

function Get-HanLinPluginFingerprints([string]$Root) {
    # Plugin checkouts are optional when consuming the verified release DLL.
    $result = [ordered]@{}
    foreach ($plugin in 'lua','octagram','predict') {
        $dir = Join-Path $Root "plugins\$plugin"
        if (!(Test-Path -LiteralPath $dir -PathType Container)) { continue }
        $inputs = Get-ChildItem -LiteralPath $dir -File -Recurse | Where-Object {
            $_.Name -eq 'CMakeLists.txt' -or $_.Extension -in '.cmake','.in','.cc','.cpp','.c','.h','.hpp','.inc','.rs','.toml'
        }
        $result[$plugin] = Get-HanLinSourceSetFingerprint $dir $inputs
    }
    return $result
}

function Assert-HanLinEngine([string]$File, [string]$SourceRoot, $Record) {
    $core = Join-Path (Split-Path -Parent $SourceRoot) 'reference\librime-reference'
    if (!$Record) {
        $recordPath = $File + '.json'
        if (!(Test-Path -LiteralPath $recordPath -PathType Leaf)) {
            $recordPath = Join-Path $PSScriptRoot 'release-engine.json'
        }
        $Record = Get-Content -Raw -LiteralPath $recordPath | ConvertFrom-Json
    }
    if (!$Record.compiler -or !$Record.dependencies -or !$Record.options -or !$Record.origin -or !$Record.features -or
        $Record.architecture -ne 'x64' -or $Record.sha256 -ne (Get-FileHash -LiteralPath $File).Hash -or
        $Record.sourceFingerprint -ne (Get-HanLinEngineSourceFingerprint $core)) {
        throw '引擎来源、核心源码指纹或文件摘要不匹配，请重新构建并验收定制引擎。'
    }
    $plugins = Get-HanLinPluginFingerprints $core
    foreach ($name in 'lua','octagram','predict') {
        if ($Record.plugins.$name -notmatch '^[0-9a-fA-F]{64}$' -or
            ($plugins[$name] -and $plugins[$name] -ne $Record.plugins.$name)) {
            throw "引擎插件源码或来源记录不匹配：$name"
        }
    }
    $bytes = [IO.File]::ReadAllBytes($File)
    $header = [BitConverter]::ToInt32($bytes, 60)
    if ([BitConverter]::ToUInt32($bytes,$header) -ne 0x4550 -or
        [BitConverter]::ToUInt16($bytes,$header+4) -ne 0x8664) { throw '需要 x64 PE 引擎。' }
    $text = [Text.Encoding]::ASCII.GetString($bytes)
    if ($text -match '(?i)[a-z]:[\\/]users[\\/]' -or
        [Text.Encoding]::Unicode.GetString($bytes) -match '(?i)[a-z]:[\\/]users[\\/]') {
        throw '引擎包含用户目录路径，请在中性路径重建。'
    }
    foreach ($feature in 'correction.bin','relearn','Lua 5.4','octagram','predict') {
        if (!$text.Contains($feature)) { throw "定制引擎缺少功能标识 $feature" }
    }
    return $Record
}

function Get-HanLinBuildArtifacts {
    [ordered]@{
        'HanLinHost.exe' = 'hanlin-tip-x64\HanLinHost.exe'
        'HanLinTools.exe' = 'hanlin-tip-x64\HanLinTools.exe'
        'HanLinTools.exe.config' = 'hanlin-tip-x64\HanLinTools.exe.config'
        'x64\HanLinTip.dll' = 'hanlin-tip-x64\HanLinTip.dll'
        'x86\HanLinTip.dll' = 'hanlin-tip-x86\HanLinTip.dll'
        'rime.dll' = 'hanlin-tip-x64\rime.dll'
    }
}
