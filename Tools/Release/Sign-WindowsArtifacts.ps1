<#
.SYNOPSIS
    Selects, locally signs, or verifies Windows Authenticode signatures for staged Lucia Engine artifacts.

.DESCRIPTION
    Supports three modes:
      - Catalog:   Writes a sorted UTF-8 (no BOM) catalog of unsigned .exe and .dll paths relative to -RootDir.
      - SignLocal: Signs cataloged or discovered targets with signtool.exe using Azure Artifact Signing dlib,
                   a PFX file, or a certificate store thumbprint, always applying an RFC 3161 SHA-256 timestamp.
      - Verify:    Asserts every cataloged target plus Apps\Editor\Editor.exe and Apps\Player\Player.exe (when
                   present) carries a valid Authenticode signature and a timestamp certificate.

    Binaries under Dotnet, node_modules, or mcp directories are excluded so bundled third-party runtimes keep
    their upstream signatures. Already validly signed third-party DLLs are skipped unless -IncludeAlreadySigned
    is specified.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$RootDir,

    [ValidateSet('Catalog', 'SignLocal', 'Verify')]
    [string]$Mode = 'Catalog',

    [string]$CatalogPath = '',

    [switch]$IncludeAlreadySigned,

    [string]$TimestampUrl = 'http://timestamp.acs.microsoft.com',

    [string]$PfxPath = '',

    [string]$PfxPassword = '',

    [string]$CertThumbprint = '',

    [string]$AzureDlibPath = '',

    [string]$AzureMetadataPath = '',

    [string]$Description = 'Lucia Engine',

    [string]$DescriptionUrl = 'https://luciaengine.com'
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

$resolvedRoot = (Resolve-Path -LiteralPath $RootDir).Path
if ([string]::IsNullOrWhiteSpace($CatalogPath)) {
    $CatalogPath = Join-Path $resolvedRoot 'lucia-sign-catalog.txt'
}

$excludedDirNames = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
foreach ($name in @('Dotnet', 'node_modules', 'mcp')) {
    [void]$excludedDirNames.Add($name)
}

function Test-IsExcludedPath {
    param([string]$RelativePath)
    $segments = $RelativePath -split '[\\/]'
    if ($segments.Count -le 1) {
        return $false
    }
    for ($i = 0; $i -lt ($segments.Count - 1); $i++) {
        if ($excludedDirNames.Contains($segments[$i])) {
            return $true
        }
    }
    return $false
}

function Get-SignTargets {
    param(
        [string]$Root,
        [bool]$IncludeSigned
    )

    $selected = [System.Collections.Generic.List[string]]::new()
    $excludedCount = 0
    $alreadySignedCount = 0

    $files = Get-ChildItem -LiteralPath $Root -Recurse -File | Where-Object {
        $_.Extension -in @('.exe', '.dll')
    }

    foreach ($file in $files) {
        $rel = [System.IO.Path]::GetRelativePath($Root, $file.FullName)
        if (Test-IsExcludedPath -RelativePath $rel) {
            $excludedCount++
            continue
        }
        if (-not $IncludeSigned) {
            $sig = Get-AuthenticodeSignature -LiteralPath $file.FullName
            if ($sig.Status -eq 'Valid') {
                $alreadySignedCount++
                continue
            }
        }
        $selected.Add($rel)
    }

    $sorted = @($selected | Sort-Object -CaseSensitive:$false)
    return [PSCustomObject]@{
        Targets            = $sorted
        ExcludedCount      = $excludedCount
        AlreadySignedCount = $alreadySignedCount
    }
}

function Resolve-SignTool {
    $cmd = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($cmd) {
        return $cmd.Source
    }
    $kitsBin = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    if (Test-Path -LiteralPath $kitsBin) {
        $candidates = @(
            Get-ChildItem -LiteralPath $kitsBin -Directory |
                Sort-Object {
                    try { [version]$_.Name } catch { [version]'0.0.0.0' }
                } -Descending |
                ForEach-Object { Join-Path $_.FullName 'x64\signtool.exe' } |
                Where-Object { Test-Path -LiteralPath $_ }
        )
        if ($candidates.Count -gt 0) {
            return $candidates[0]
        }
    }
    throw 'Could not locate signtool.exe on PATH or under Windows Kits\10\bin.'
}

function Read-CatalogEntries {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) {
        return @()
    }
    return @(
        Get-Content -LiteralPath $Path -Encoding UTF8 |
            ForEach-Object { $_.Trim() } |
            Where-Object { $_ -ne '' }
    )
}

switch ($Mode) {
    'Catalog' {
        $scan = Get-SignTargets -Root $resolvedRoot -IncludeSigned ([bool]$IncludeAlreadySigned)
        $targets = @($scan.Targets)

        $catalogDir = Split-Path -Parent $CatalogPath
        if (-not [string]::IsNullOrWhiteSpace($catalogDir) -and -not (Test-Path -LiteralPath $catalogDir)) {
            New-Item -ItemType Directory -Path $catalogDir -Force | Out-Null
        }

        $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
        [System.IO.File]::WriteAllLines($CatalogPath, [string[]]$targets, $utf8NoBom)

        Write-Host "Catalog wrote $($targets.Count) file(s) to $CatalogPath (excluded=$($scan.ExcludedCount), alreadySigned=$($scan.AlreadySignedCount))."

        $editorExe = Join-Path $resolvedRoot 'Apps\Editor\Editor.exe'
        if ($targets.Count -eq 0) {
            if (-not (Test-Path -LiteralPath $editorExe)) {
                throw "Catalog selected zero files and required binary $editorExe was not found under $resolvedRoot."
            }
            $editorSig = Get-AuthenticodeSignature -LiteralPath $editorExe
            if ($editorSig.Status -ne 'Valid') {
                throw "Catalog selected zero files, but $editorExe is not validly signed (status=$($editorSig.Status))."
            }
        }
    }

    'SignLocal' {
        $hasAzureDlib = (-not [string]::IsNullOrWhiteSpace($AzureDlibPath)) -or (-not [string]::IsNullOrWhiteSpace($AzureMetadataPath))
        $hasPfx = -not [string]::IsNullOrWhiteSpace($PfxPath)
        $hasThumbprint = -not [string]::IsNullOrWhiteSpace($CertThumbprint)

        $credModes = @($hasAzureDlib, $hasPfx, $hasThumbprint) | Where-Object { $_ }
        if ($credModes.Count -ne 1) {
            throw 'Specify exactly one signing credential mode: (-AzureDlibPath and -AzureMetadataPath), -PfxPath, or -CertThumbprint.'
        }
        if ($hasAzureDlib) {
            if ([string]::IsNullOrWhiteSpace($AzureDlibPath) -or [string]::IsNullOrWhiteSpace($AzureMetadataPath)) {
                throw 'Both -AzureDlibPath and -AzureMetadataPath are required for Azure Artifact Signing dlib mode.'
            }
            if (-not (Test-Path -LiteralPath $AzureDlibPath)) {
                throw "Azure signing dlib not found: $AzureDlibPath"
            }
            if (-not (Test-Path -LiteralPath $AzureMetadataPath)) {
                throw "Azure signing metadata JSON not found: $AzureMetadataPath"
            }
        }
        if ($hasPfx -and -not (Test-Path -LiteralPath $PfxPath)) {
            throw "PFX certificate file not found: $PfxPath"
        }

        $targets = @(Read-CatalogEntries -Path $CatalogPath)
        if ($targets.Count -eq 0) {
            $scan = Get-SignTargets -Root $resolvedRoot -IncludeSigned ([bool]$IncludeAlreadySigned)
            $targets = @($scan.Targets)
        }
        if ($targets.Count -eq 0) {
            Write-Host 'No files require signing.'
            break
        }

        $signtool = Resolve-SignTool
        $commonArgs = @(
            'sign',
            '/fd', 'SHA256',
            '/tr', $TimestampUrl,
            '/td', 'SHA256',
            '/d', $Description,
            '/du', $DescriptionUrl
        )
        if ($hasAzureDlib) {
            $commonArgs += @('/dlib', $AzureDlibPath, '/dmdf', $AzureMetadataPath)
        } elseif ($hasPfx) {
            $commonArgs += @('/f', $PfxPath)
            if (-not [string]::IsNullOrWhiteSpace($PfxPassword)) {
                $commonArgs += @('/p', $PfxPassword)
            }
        } else {
            $commonArgs += @('/sha1', $CertThumbprint)
        }

        $fullPaths = @($targets | ForEach-Object { Join-Path $resolvedRoot $_ })
        # Batch invocations to stay well below Windows CreateProcess command-line length limits.
        $batchSize = 25
        for ($offset = 0; $offset -lt $fullPaths.Count; $offset += $batchSize) {
            $end = [Math]::Min($offset + $batchSize - 1, $fullPaths.Count - 1)
            $batch = @($fullPaths[$offset..$end])
            Write-Host "Signing batch $($offset + 1)..$($end + 1) of $($fullPaths.Count)..."
            & $signtool @commonArgs @batch
        }
    }

    'Verify' {
        $checkSet = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
        foreach ($rel in (Read-CatalogEntries -Path $CatalogPath)) {
            [void]$checkSet.Add($rel)
        }
        foreach ($requiredRel in @('Apps\Editor\Editor.exe', 'Apps\Player\Player.exe')) {
            $requiredFull = Join-Path $resolvedRoot $requiredRel
            if (Test-Path -LiteralPath $requiredFull) {
                [void]$checkSet.Add($requiredRel)
            }
        }

        $toCheck = @($checkSet | Sort-Object -CaseSensitive:$false)
        if ($toCheck.Count -eq 0) {
            throw "No binaries found to verify under $resolvedRoot."
        }

        $failures = [System.Collections.Generic.List[string]]::new()
        foreach ($rel in $toCheck) {
            $full = Join-Path $resolvedRoot $rel
            if (-not (Test-Path -LiteralPath $full)) {
                $failures.Add("$rel : missing file")
                continue
            }
            $sig = Get-AuthenticodeSignature -LiteralPath $full
            if ($sig.Status -ne 'Valid') {
                $failures.Add("$rel : invalid signature (status=$($sig.Status), message=$($sig.StatusMessage))")
                continue
            }
            if ($null -eq $sig.TimeStamperCertificate) {
                $failures.Add("$rel : missing RFC 3161 timestamp certificate")
            }
        }

        if ($failures.Count -gt 0) {
            $details = ($failures | ForEach-Object { "  - $_" }) -join [Environment]::NewLine
            throw "Signature verification failed for $($failures.Count) of $($toCheck.Count) file(s):$([Environment]::NewLine)$details"
        }
        Write-Host "Verified valid timestamped Authenticode signatures on $($toCheck.Count) file(s)."
    }
}
