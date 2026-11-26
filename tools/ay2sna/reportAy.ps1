# LLM Generated
# Scan recursively from the script's directory for .ay files and report IM mode per song

$root = if ($PSScriptRoot) { $PSScriptRoot } else { (Get-Location).Path }

function Read-BE16([byte[]]$b, [int]$o) {
    if ($o -lt 0 -or ($o + 1) -ge $b.Length) {
        throw "Out-of-bounds BE16 read at offset $o"
    }
    return ([int]$b[$o] -shl 8) -bor [int]$b[$o + 1]
}

function Read-Rel([byte[]]$b, [int]$o) {
    $v = Read-BE16 $b $o
    $signed = if ($v -band 0x8000) { $v - 0x10000 } else { $v }
    return $o + $signed
}

function Read-CStr([byte[]]$b, [int]$o) {
    if ($o -lt 0 -or $o -ge $b.Length) { return "" }
    $end = $o
    while ($end -lt $b.Length -and $b[$end] -ne 0) { $end++ }
    return [System.Text.Encoding]::ASCII.GetString($b, $o, $end - $o)
}

$results = foreach ($file in Get-ChildItem -Path $root -Filter "*.ay" -File -Recurse) {
    try {
        [byte[]]$data = [System.IO.File]::ReadAllBytes($file.FullName)
        if ($data.Length -lt 20) {
            throw "File too short"
        }
        $magic = [System.Text.Encoding]::ASCII.GetString($data, 0, 8)
        if ($magic -ne "ZXAYEMUL") {
            throw "Not a ZXAYEMUL file ($magic)"
        }

        $songCount = [int]$data[16] + 1
        $table = Read-Rel $data 18

        for ($i = 0; $i -lt $songCount; $i++) {
            $entry = $table + (4 * $i)
            $name  = Read-CStr $data (Read-Rel $data $entry)
            $songData = Read-Rel $data ($entry + 2)
            $pts  = Read-Rel $data ($songData + 10)
            $intr = Read-BE16 $data ($pts + 4)

            [PSCustomObject]@{
                File   = $file.Name
                Song   = $i
                Title  = $name
                INTR   = "0x{0:X4}" -f $intr
                IMMode = if ($intr -ne 0) { "IM 1" } else { "IM 2" }
            }
        }
    }
    catch {
        [PSCustomObject]@{
            File   = $file.Name
            Song   = "-"
            Title  = ""
            INTR   = "-"
            IMMode = "Error: $($_.Exception.Message)"
        }
    }
}

$results | Format-Table -AutoSize