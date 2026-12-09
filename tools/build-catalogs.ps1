# Compiles po/<lang>.po into GNU gettext MO catalogs and generates the C++
# byte arrays embedded in tuxjs. No external gettext tools are required.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$poDir = Join-Path $root 'po'
$outDir = Join-Path $root 'src\i18n'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

function Unescape-Po([string]$s) {
    $s = $s -replace '\\n', "`n" -replace '\\t', "`t" -replace '\\r', "`r"
    $s = $s -replace '\\"', '"' -replace '\\\\', '\'
    return $s
}

function Read-Po([string]$path) {
    $entries = [System.Collections.Generic.List[object]]::new()
    $msgid = $null
    $msgstr = $null
    $field = $null
    foreach ($line in [System.IO.File]::ReadAllLines($path, [System.Text.Encoding]::UTF8)) {
        $trimmed = $line.Trim()
        if ($trimmed -eq '' -or $trimmed.StartsWith('#')) {
            if ($null -ne $msgid -and $null -ne $msgstr) {
                $entries.Add([pscustomobject]@{ Id = $msgid; Str = $msgstr })
                $msgid = $null; $msgstr = $null; $field = $null
            }
            continue
        }
        if ($trimmed.StartsWith('msgid ')) {
            $msgid = Unescape-Po ($trimmed.Substring(6).Trim('"'))
            $field = 'id'
        } elseif ($trimmed.StartsWith('msgstr ')) {
            $msgstr = Unescape-Po ($trimmed.Substring(7).Trim('"'))
            $field = 'str'
        } elseif ($trimmed.StartsWith('"')) {
            $value = Unescape-Po ($trimmed.Trim('"'))
            if ($field -eq 'id') { $msgid += $value }
            elseif ($field -eq 'str') { $msgstr += $value }
        }
    }
    if ($null -ne $msgid -and $null -ne $msgstr) {
        $entries.Add([pscustomobject]@{ Id = $msgid; Str = $msgstr })
    }
    return $entries
}

function Build-Mo([object[]]$entries) {
    $sorted = [object[]]@($entries)
    [Array]::Sort($sorted, [System.Collections.Generic.Comparer[object]]::Create(
        [System.Comparison[object]]{ param($a, $b)
            [System.StringComparer]::Ordinal.Compare([string]$a.Id, [string]$b.Id)
        }))
    $count = $sorted.Count
    $headerSize = 28
    $tableSize = 8 * $count
    $origTable = $headerSize
    $transTable = $origTable + $tableSize
    $dataStart = $transTable + $tableSize

    $origBytes = [System.Collections.Generic.List[byte]]::new()
    $transBytes = [System.Collections.Generic.List[byte]]::new()
    $data = [System.Collections.Generic.List[byte]]::new()
    $utf8 = [System.Text.UTF8Encoding]::new($false)
    foreach ($entry in $sorted) {
        $idBytes = $utf8.GetBytes($entry.Id)
        [byte[]]$strBytes = if ([string]::IsNullOrEmpty($entry.Str)) { [byte[]]::new(0) } else { $utf8.GetBytes($entry.Str) }

        foreach ($b in [BitConverter]::GetBytes([int]$idBytes.Length)) { $origBytes.Add($b) }
        foreach ($b in [BitConverter]::GetBytes([int]($dataStart + $data.Count))) { $origBytes.Add($b) }
        $data.AddRange($idBytes)
        $data.Add(0)

        foreach ($b in [BitConverter]::GetBytes([int]$strBytes.Length)) { $transBytes.Add($b) }
        foreach ($b in [BitConverter]::GetBytes([int]($dataStart + $data.Count))) { $transBytes.Add($b) }
        $data.AddRange($strBytes)
        $data.Add(0)
    }

    $ms = [System.IO.MemoryStream]::new()
    $w = [System.IO.BinaryWriter]::new($ms)
    $w.Write([byte]0xDE); $w.Write([byte]0x12); $w.Write([byte]0x04); $w.Write([byte]0x95)
    $w.Write([uint32]0)
    $w.Write([uint32]$count)
    $w.Write([uint32]$origTable)
    $w.Write([uint32]$transTable)
    $w.Write([uint32]0)
    $w.Write([uint32]0)
    $w.Write($origBytes.ToArray())
    $w.Write($transBytes.ToArray())
    $w.Write($data.ToArray())
    $w.Flush()
    return $ms.ToArray()
}

$headerLines = [System.Collections.Generic.List[string]]::new()
$headerLines.Add('// Generated from po/*.po. Do not hand-edit the binary arrays.')
$headerLines.Add('#pragma once')
$headerLines.Add('namespace tuxjs { namespace i18n {')
$sourceLines = [System.Collections.Generic.List[string]]::new()
$sourceLines.Add('// Generated from po/*.po. Do not hand-edit the binary arrays.')
$sourceLines.Add('#include "i18n/catalog_data.h"')
$sourceLines.Add('namespace tuxjs { namespace i18n {')

foreach ($lang in @('en','fr','es')) {
    $entries = @(Read-Po (Join-Path $poDir "$lang.po"))
    $bytes = Build-Mo $entries
    [System.IO.File]::WriteAllBytes((Join-Path $poDir "$lang.mo"), $bytes)

    $array = "mo_$lang"
    $headerLines.Add("extern const unsigned char $array[];")
    $headerLines.Add("extern const unsigned int ${array}_size;")
    $sourceLines.Add("const unsigned char $array[] = {")
    for ($i = 0; $i -lt $bytes.Length; $i += 16) {
        $chunk = $bytes[$i..([Math]::Min($i + 15, $bytes.Length - 1))]
        $sourceLines.Add('    ' + (($chunk | ForEach-Object { '0x{0:X2}' -f $_ }) -join ', ') + ',')
    }
    $sourceLines.Add('};')
    $sourceLines.Add("const unsigned int ${array}_size = sizeof($array);")
    Write-Host "$lang : $($entries.Count) messages, $($bytes.Length) bytes"
}

$headerLines.Add('} } // namespace tuxjs::i18n')
$sourceLines.Add('} } // namespace tuxjs::i18n')
[System.IO.File]::WriteAllLines((Join-Path $outDir 'catalog_data.h'), $headerLines, [System.Text.UTF8Encoding]::new($false))
[System.IO.File]::WriteAllLines((Join-Path $outDir 'catalog_data.cpp'), $sourceLines, [System.Text.UTF8Encoding]::new($false))
