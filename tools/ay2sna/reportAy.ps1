# Scan recursively for .ay files and report detailed info per song:
# IM mode, timing, entry points, memory footprint, screen-memory usage, SNA-conversion hazards.
#
# Usage:
#   .\ay-info.ps1                    # scan from the script's directory, compact table
#   .\ay-info.ps1 -Detailed          # full per-song listing including every memory block
#   .\ay-info.ps1 -Path D:\AY        # scan a different folder

param(
    [string]$Path,
    [switch]$Detailed
)

$root = if ($Path) { (Resolve-Path $Path).Path }
        elseif ($PSScriptRoot) { $PSScriptRoot }
        else { (Get-Location).Path }

# Spectrum 48K memory map
$PIX_LO = 0x4000; $PIX_HI = 0x57FF   # screen bitmap
$ATT_LO = 0x5800; $ATT_HI = 0x5AFF   # screen attributes
$LOW_LO = 0x0000; $LOW_HI = 0x3FFF   # ROM area (not loadable in a 48K .SNA)
$STUB_ADDR = 0x5B00                  # where ay2sna places its IM1/IM2 stub

# ---------- low-level readers ----------

function Read-U8([byte[]]$b, [int]$o) {
    if ($o -lt 0 -or $o -ge $b.Length) { throw "Out-of-bounds byte read at offset $o" }
    return [int]$b[$o]
}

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
    # Latin-1 so accented author/title characters survive
    return [System.Text.Encoding]::GetEncoding(28591).GetString($b, $o, $end - $o)
}

# Relative string pointer; a raw value of 0 means "no string"
function Read-RelStr([byte[]]$b, [int]$o) {
    if ((Read-BE16 $b $o) -eq 0) { return "" }
    return Read-CStr $b (Read-Rel $b $o)
}

# ---------- helpers ----------

function Hex4([int]$v) { return "0x{0:X4}" -f $v }

function Get-Overlap([int]$a, [int]$e, [int]$lo, [int]$hi) {
    $s = [Math]::Max($a, $lo)
    $t = [Math]::Min($e, $hi)
    if ($t -lt $s) { return 0 }
    return ($t - $s + 1)
}

function Get-Region([int]$a) {
    if ($a -lt 0x4000)      { return "ROM area" }
    elseif ($a -le $PIX_HI) { return "screen pixels" }
    elseif ($a -le $ATT_HI) { return "screen attrs" }
    else                    { return "RAM" }
}

function Format-Frames([int]$f) {
    if ($f -eq 0) { return "unknown" }
    $s = [int][Math]::Round($f / 50.0)
    return "{0}:{1:D2}" -f [int][Math]::Floor($s / 60), ($s % 60)
}

# Every row has the same properties so Format-Table lines up even with errors
function New-Row([hashtable]$Values) {
    $row = [ordered]@{
        File = ''; Song = '-'; Title = ''; Author = ''; Misc = ''
        FileVer = ''; PlayerVer = ''
        Time = ''; Fade = ''; IM = ''
        INIT = ''; INTR = ''; SP = ''; HiReg = ''; LoReg = ''
        Blocks = ''; Bytes = ''; Range = ''
        Screen = ''; ScrBytes = ''; PixBytes = ''; AttrBytes = ''
        Notes = ''; BlockList = ''
    }
    foreach ($k in $Values.Keys) { $row[$k] = $Values[$k] }
    return [PSCustomObject]$row
}

# ---------- main scan ----------

$results = foreach ($file in Get-ChildItem -Path $root -Filter "*.ay" -File -Recurse) {
    $rel = $file.FullName
    if ($rel.StartsWith($root)) { $rel = $rel.Substring($root.Length).TrimStart('\', '/') }

    try {
        [byte[]]$data = [System.IO.File]::ReadAllBytes($file.FullName)
        if ($data.Length -lt 20) { throw "File too short" }

        $magic = [System.Text.Encoding]::ASCII.GetString($data, 0, 8)
        if ($magic -ne "ZXAYEMUL") { throw "Not a ZXAYEMUL file ($magic)" }

        # --- file header ---
        $fileVer    = Read-U8 $data 8
        $playerVer  = Read-U8 $data 9
        $special    = Read-BE16 $data 10
        $author     = Read-RelStr $data 12
        $misc       = Read-RelStr $data 14
        $songCount  = (Read-U8 $data 16) + 1
        $firstSong  = Read-U8 $data 17
        $table      = Read-Rel $data 18

        for ($i = 0; $i -lt $songCount; $i++) {
            try {
                $notes = [System.Collections.Generic.List[string]]::new()
                if ($i -eq $firstSong) { $notes.Add("default song") }
                if ($special -ne 0)    { $notes.Add("has special m68k player") }

                # --- song entry / song data ---
                $entry  = $table + (4 * $i)
                $name   = Read-CStr $data (Read-Rel $data $entry)
                $sd     = Read-Rel $data ($entry + 2)
                $length = Read-BE16 $data ($sd + 4)
                $fade   = Read-BE16 $data ($sd + 6)
                $hiReg  = Read-U8 $data ($sd + 8)
                $loReg  = Read-U8 $data ($sd + 9)
                $pts    = Read-Rel $data ($sd + 10)
                $pBlk   = Read-Rel $data ($sd + 12)

                # --- points ---
                $sp   = Read-BE16 $data $pts
                $init = Read-BE16 $data ($pts + 2)
                $intr = Read-BE16 $data ($pts + 4)

                # --- blocks ---
                $blocks = @()
                $o = $pBlk
                $guard = 0
                while ($true) {
                    $a = Read-BE16 $data $o
                    if ($a -eq 0) { break }
                    $len = Read-BE16 $data ($o + 2)
                    $off = Read-Rel  $data ($o + 4)

                    $eff = [Math]::Min($len, 0x10000 - $a)    # clamp at 64K like DeliAY
                    $flags = @()
                    if ($eff -lt $len) { $flags += "clamped at 64K" }
                    if ($off -lt 0 -or $off -gt $data.Length) {
                        $eff = 0; $flags += "offset outside file"
                    }
                    elseif ($off + $eff -gt $data.Length) {
                        $eff = $data.Length - $off; $flags += "truncated (past EOF)"
                    }

                    $blocks += [PSCustomObject]@{ Addr = $a; Len = $eff; Flags = $flags }
                    $o += 6
                    $guard++
                    if ($guard -gt 512) { throw "Block table not terminated" }
                }

                if ($blocks.Count -eq 0) { throw "No blocks in song" }

                # INIT of 0 means "start at the first block"
                $initEff = $init
                if ($init -eq 0) {
                    $initEff = $blocks[0].Addr
                    $notes.Add("INIT=0 (uses first block)")
                }

                # --- IM mode / SNA stub size (matches ay2sna) ---
                $im = if ($intr -ne 0) { "IM 1" } else { "IM 2" }
                $stubSize = if ($intr -eq 0) { 10 } else { 13 }
                $stubEnd  = $STUB_ADDR + $stubSize - 1

                # --- memory analysis ---
                $total = 0; $pix = 0; $att = 0; $low = 0; $stub = 0
                $minA = 0x10000; $maxE = -1
                $lines = @()

                foreach ($blk in $blocks) {
                    $a = $blk.Addr
                    $e = $a + $blk.Len - 1
                    $total += $blk.Len
                    if ($blk.Len -gt 0) {
                        if ($a -lt $minA) { $minA = $a }
                        if ($e -gt $maxE) { $maxE = $e }
                    }

                    $p  = Get-Overlap $a $e $PIX_LO $PIX_HI
                    $at = Get-Overlap $a $e $ATT_LO $ATT_HI
                    $lw = Get-Overlap $a $e $LOW_LO $LOW_HI
                    $st = Get-Overlap $a $e $STUB_ADDR $stubEnd
                    $pix += $p; $att += $at; $low += $lw; $stub += $st

                    $tags = @()
                    if ($p  -gt 0) { $tags += "screen pixels" }
                    if ($at -gt 0) { $tags += "screen attrs" }
                    if ($lw -gt 0) { $tags += "below 0x4000" }
                    if ($st -gt 0) { $tags += "ay2sna stub clash" }
                    $tags += $blk.Flags

                    $line = "{0}-{1}  {2,6} B" -f (Hex4 $a), (Hex4 ([Math]::Max($e, 0))), $blk.Len
                    if ($tags.Count) { $line += "  [" + ($tags -join ", ") + "]" }
                    $lines += $line
                }

                $screenParts = @()
                if ($pix -gt 0) { $screenParts += "Pixels" }
                if ($att -gt 0) { $screenParts += "Attrs" }
                $screen = if ($screenParts.Count) { $screenParts -join "+" } else { "No" }

                # --- notes ---
                if ($sp -eq 0) {
                    $notes.Add("SP unset")
                }
                else {
                    $spRegion = Get-Region (($sp - 1) -band 0xFFFF)   # push decrements first
                    if ($spRegion -like "screen*") { $notes.Add("stack in $spRegion") }
                    elseif ($spRegion -eq "ROM area") { $notes.Add("stack in ROM area") }
                }
                $initRegion = Get-Region $initEff
                if ($initRegion -like "screen*") { $notes.Add("INIT in $initRegion") }
                if ($intr -ne 0) {
                    $intrRegion = Get-Region $intr
                    if ($intrRegion -like "screen*") { $notes.Add("INTR in $intrRegion") }
                }
                if ($low  -gt 0) { $notes.Add("$low B below 0x4000 (dropped by ay2sna)") }
                if ($stub -gt 0) { $notes.Add("clashes with ay2sna stub") }
                if ($blocks | Where-Object { $_.Flags.Count }) { $notes.Add("damaged block(s)") }

                $range = if ($maxE -ge 0) { "{0}-{1}" -f (Hex4 $minA), (Hex4 $maxE) } else { "-" }

                New-Row @{
                    File      = $rel
                    Song      = $i
                    Title     = $name
                    Author    = $author
                    Misc      = $misc
                    FileVer   = $fileVer
                    PlayerVer = $playerVer
                    Time      = Format-Frames $length
                    Fade      = if ($fade -eq 0) { "-" } else { "{0:N1}s" -f ($fade / 50.0) }
                    IM        = $im
                    INIT      = Hex4 $initEff
                    INTR      = Hex4 $intr
                    SP        = Hex4 $sp
                    HiReg     = "0x{0:X2}" -f $hiReg
                    LoReg     = "0x{0:X2}" -f $loReg
                    Blocks    = $blocks.Count
                    Bytes     = $total
                    Range     = $range
                    Screen    = $screen
                    ScrBytes  = $pix + $att
                    PixBytes  = $pix
                    AttrBytes = $att
                    Notes     = ($notes -join "; ")
                    BlockList = ($lines -join "`n")
                }
            }
            catch {
                New-Row @{
                    File  = $rel
                    Song  = $i
                    IM    = "Error: $($_.Exception.Message)"
                }
            }
        }
    }
    catch {
        New-Row @{
            File = $rel
            IM   = "Error: $($_.Exception.Message)"
        }
    }
}

# ---------- output ----------

if (-not $results) {
    Write-Host "No .ay files found under $root"
    return
}

if ($Detailed) {
    $results | Format-List `
        File, Song, Title, Author, Misc, FileVer, PlayerVer, Time, Fade, IM,
        INIT, INTR, SP, HiReg, LoReg, Blocks, Bytes, Range,
        Screen, PixBytes, AttrBytes, Notes, BlockList
}
else {
    $results | Format-Table `
        File, Song, Title, Time, IM, INIT, INTR, SP, Blocks, Bytes, Range,
        Screen, ScrBytes, Notes -AutoSize -Wrap
}

$ok        = @($results | Where-Object { $_.Song -ne '-' -and $_.Screen -ne '' })
$withScr   = @($ok | Where-Object { $_.Screen -ne 'No' })
$im1       = @($ok | Where-Object { $_.IM -eq 'IM 1' })
$im2       = @($ok | Where-Object { $_.IM -eq 'IM 2' })
$errors    = @($results | Where-Object { $_.IM -like 'Error*' })

Write-Host ("{0} song(s): {1} IM 1, {2} IM 2, {3} use screen memory, {4} error(s)" -f `
    $ok.Count, $im1.Count, $im2.Count, $withScr.Count, $errors.Count)