# Writes the fonts of kit\fonts into kit\font_data.blood, after tools\make_fonts.py or tools\make_icons.py changed them.
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot)
blood build embed.main -o out\embed.exe
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$cuts = 'text', 'strong', 'title', 'h1', 'h2', 'h3', 'bold', 'brand', 'icon17', 'icon20', 'icon24', 'icon28'
& .\out\embed.exe kit\font_data.blood buk ($cuts | ForEach-Object { "$($_.ToUpper())=kit/fonts/$_.ttf" })
exit $LASTEXITCODE
