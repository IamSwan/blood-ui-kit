<#
.SYNOPSIS
Types Japanese into a field of the gallery with the input method of Windows, on a build machine: it adds a language to
Windows and types for real, so it is not for a computer somebody uses. It needs out\gallery.exe.
#>
param([string]$Shots = 'out\shots\ime')
$ErrorActionPreference = 'Stop'
if (-not $env:CI) { throw 'This is for a build machine: it adds a language to Windows.' }
Set-Location "$PSScriptRoot\.."
New-Item -ItemType Directory -Force $Shots | Out-Null
$Shots = (Resolve-Path $Shots).Path
$script:bad = 0
function Check([string]$What, [bool]$Is) { Write-Host ("{0} {1}" -f $(if ($Is) { 'ok  ' } else { $script:bad++; 'FAIL' }), $What) }
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Windows.Forms, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class K {
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, uint d, UIntPtr e);
    [DllImport("user32.dll")] public static extern void keybd_event(byte v, byte s, uint f, UIntPtr e);
    [DllImport("user32.dll")] public static extern uint MapVirtualKeyW(uint v, uint t);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr LoadKeyboardLayoutW(string id, uint f);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("imm32.dll")] public static extern IntPtr ImmGetDefaultIMEWnd(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr p);
    [DllImport("user32.dll")] public static extern IntPtr GetKeyboardLayout(uint t);
    public static void Click(int x, int y) { SetCursorPos(x, y); System.Threading.Thread.Sleep(150); mouse_event(2, 0, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(60); mouse_event(4, 0, 0, 0, UIntPtr.Zero); }
    public static void Key(byte v) { byte s = (byte)MapVirtualKeyW(v, 0); keybd_event(v, s, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(40); keybd_event(v, s, 2, UIntPtr.Zero); System.Threading.Thread.Sleep(120); }
}
"@
function Snap([string]$Name) {
    $r = [Windows.Forms.Screen]::PrimaryScreen.Bounds
    $b = New-Object Drawing.Bitmap $r.Width, $r.Height
    $g = [Drawing.Graphics]::FromImage($b)
    $g.CopyFromScreen(0, 0, 0, 0, $b.Size)
    $b.Save("$Shots\$Name.png")
    $g.Dispose(); $b.Dispose()
}
if ((Get-WindowsCapability -Online -Name 'Language.Basic~~~ja-JP~0.0.1.0').State -ne 'Installed') {
    Add-WindowsCapability -Online -Name 'Language.Basic~~~ja-JP~0.0.1.0' | Out-Host
}
$list = Get-WinUserLanguageList
$list.Add('ja-JP')
Set-WinUserLanguageList $list -Force
Get-WinUserLanguageList | Format-List LanguageTag, InputMethodTips | Out-Host
Start-Sleep 3

$app = Start-Process out\gallery.exe -PassThru
Start-Sleep 6
$app.Refresh()
$h = $app.MainWindowHandle
function Named([string]$Name) {
    [Windows.Automation.AutomationElement]::FromHandle($h).FindAll('Descendants', [Windows.Automation.Condition]::TrueCondition) |
        Where-Object { $_.Current.Name -eq $Name } | Sort-Object { $_.Current.ControlType -ne [Windows.Automation.ControlType]::Edit } | Select-Object -First 1
}
function Press([string]$Name) {
    $r = (Named $Name).Current.BoundingRectangle
    Write-Host "$Name at $r"
    [K]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + [Math]::Min($r.Height / 2, 20)))
    Start-Sleep 1
}
function Said([string]$Name) { $p = $null; if ((Named $Name).TryGetCurrentPattern([Windows.Automation.ValuePattern]::Pattern, [ref]$p)) { $p.Current.Value } }
function Shown([string]$Text) { "'$Text' " + (($Text.ToCharArray() | ForEach-Object { '{0:x4}' -f [int]$_ }) -join ' ') }
$word = -join [char[]](0x65E5, 0x672C, 0x8A9E)

# Types a word into the field that has the keys, chooses its Kanji and takes them.
function Compose([string]$Field, [string]$Tag) {
    [K]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero); [K]::Key(0x41); [K]::keybd_event(0x11, 0, 2, [UIntPtr]::Zero); [K]::Key(0x2E)
    # Japanese for this window: its input method, open, for Hiragana.
    [void][K]::PostMessageW($h, 0x50, [IntPtr]::Zero, [K]::LoadKeyboardLayoutW('00000411', 1))
    Start-Sleep 3
    Write-Host ('the layout of the window: {0:x}' -f [K]::GetKeyboardLayout([K]::GetWindowThreadProcessId($h, [IntPtr]::Zero)).ToInt64())
    $ime = [K]::ImmGetDefaultIMEWnd($h)
    [void][K]::SendMessageW($ime, 0x283, [IntPtr]6, [IntPtr]1)
    [void][K]::SendMessageW($ime, 0x283, [IntPtr]2, [IntPtr]9)
    Start-Sleep 1
    Check "$Tag`: the window is in front" ([K]::GetForegroundWindow() -eq $h)
    foreach ($c in 'NIHONGO'.ToCharArray()) { [K]::Key([byte]$c) }
    Start-Sleep 1
    Snap "$Tag-1-composing"
    Write-Host "while it composes: $(Shown (Said $Field))"
    [K]::Key(0x20)
    Start-Sleep 1
    Snap "$Tag-2-converted"
    Write-Host "converted: $(Shown (Said $Field))"
    [K]::Key(0x0D)
    Start-Sleep 1
    Snap "$Tag-3-taken"
    $taken = Said $Field
    Write-Host "taken: $(Shown $taken)"
    Check "$Tag`: the field has the word in Kanji" ($taken -eq $word)
    # Escape gives up what is being composed, and the text stays.
    foreach ($c in 'KA'.ToCharArray()) { [K]::Key([byte]$c) }
    Start-Sleep 1
    [K]::Key(0x1B)
    Start-Sleep 1
    Snap "$Tag-4-given-up"
    Write-Host "given up: $(Shown (Said $Field))"
    Check "$Tag`: giving up leaves the text as it was" ((Said $Field) -eq $taken)
}
Press 'Rename'
Compose 'Name' 'field'
[K]::Key(0x1B); [K]::Key(0x1B)
Start-Sleep 1
Press 'Text'
Press 'Note'
Compose 'Note' 'text'
$app.Kill()
exit $script:bad