<#
.SYNOPSIS
    Flies the editor camera of a windowed run with no one at the mouse, for frame timings (--frame-times) and
    screenshots of a scene from a moving camera.

.DESCRIPTION
    Windows only (Windows PowerShell 5.1 or later). Starts -Exe with -Arguments, or attaches to the running
    process -Name, waits until it has a window and -LoadSeconds more, then flies the editor camera for -Seconds:
    the right mouse button held over the middle of the window (the editor's viewport) and W, D, S, A, E, Q held in
    turn for 1.5 s each. Then it closes the window (WM_CLOSE).

    The input is posted window messages, as aegis-test's input check posts them (tests/device/checks/input.cpp):
    the window needn't have the focus, and the real mouse and keyboard stay free. The camera then moves but doesn't
    turn: while the real cursor is off the window, GLFW follows each posted mouse move with a mouse-leave, so ImGui
    sees no mouse movement (with the focus, ImGui reads the real cursor instead, and the camera turns towards it
    once as the flight starts). -TakeMouse turns it too, with the mouse moving in a slow figure eight: for the
    flight the window stays on top and the real cursor rests over its middle, then both go back. Don't touch the
    mouse meanwhile.

    With -Shots, it saves the window at those times, in seconds after the flight starts, through
    tools/capture-window.ps1 -Name: <ShotPrefix>-<seconds>s.png, and one before the flight, <ShotPrefix>-start.png
    (which also loads the capture code, so the timed shots don't hold up the flight). A shot holds up the window
    for a few frames too: time a run without -Shots.

    A started process writes its stderr to <LogPrefix>.stderr.txt and its stdout to <LogPrefix>.stdout.txt. After
    WM_CLOSE it is killed if it is still open after 10 s (behind an unsaved-changes prompt). The script then prints
    the [error] lines of its stderr (validation errors among them) and exits 1 if there are any or the process
    failed. An attached process is closed too, but its output and exit code are not checked.

    Read the log with tools/frame-times.py. Paths are relative to the current location.

.EXAMPLE
    tools/fly-camera.ps1 -Exe build/windows-clang-dev/games/examples/Examples-Editor.exe -Arguments '--scene','scenes/sponza.scene','--frame-times','out.csv' -LoadSeconds 15 -Seconds 60 -Shots 5,30,55 -TakeMouse
    python tools/frame-times.py out.csv --skip 15

.EXAMPLE
    tools/fly-camera.ps1 -Name Examples-Editor -LoadSeconds 0 -Seconds 20
#>
[CmdletBinding(DefaultParameterSetName = 'Start')]
param(
    [Parameter(Mandatory = $true, ParameterSetName = 'Start')] [string] $Exe,
    [Parameter(ParameterSetName = 'Start')] [string[]] $Arguments = @(),
    [Parameter(ParameterSetName = 'Start')] [string] $LogPrefix = 'fly-camera',
    [Parameter(Mandatory = $true, ParameterSetName = 'Attach')] [string] $Name,
    [double] $LoadSeconds = 10,
    [double] $Seconds = 60,
    [double[]] $Shots = @(),
    [string] $ShotPrefix = 'fly',
    [switch] $TakeMouse
)

$ErrorActionPreference = 'Stop'

if (-not ('AegisFly' -as [type])) {
    Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class AegisFly
{
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)]
    public struct Point { public int X, Y; }
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hwnd, out Rect rect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hwnd, ref Point point);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr hwnd, uint message, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern uint MapVirtualKeyW(uint code, uint mapType);
    // A move and a click at the same point, microseconds apart, so the window takes both in one pass of its events
    public static void PostClick(IntPtr hwnd, uint down, IntPtr wParam, IntPtr point)
    {
        PostMessageW(hwnd, 0x0200, IntPtr.Zero, point);
        PostMessageW(hwnd, down, wParam, point);
    }
}
'@
}
# Physical pixels, as the window's client coordinates and the cursor's position are
[void][AegisFly]::SetProcessDPIAware()

$WM_CLOSE = 0x0010
$WM_KEYDOWN = 0x0100
$WM_KEYUP = 0x0101
$WM_MOUSEMOVE = 0x0200
$WM_RBUTTONDOWN = 0x0204
$WM_RBUTTONUP = 0x0205
$MK_RBUTTON = 0x0002
$MAPVK_VK_TO_VSC = 0
$HWND_TOPMOST = [IntPtr](-1)
$HWND_NOTOPMOST = [IntPtr](-2)
$SWP_NOSIZE_NOMOVE_NOACTIVATE = 0x0001 -bor 0x0002 -bor 0x0010

# The keys the editor flies with, in turn; each held this long
$keys = 'W', 'D', 'S', 'A', 'E', 'Q'
$keySeconds = 1.5
# The figure eight: its size as a share of the window's smaller side, and the time one loop takes
$figureScale = 0.04
$figureSeconds = 8.0

$started = $PSCmdlet.ParameterSetName -eq 'Start'
if ($started) {
    $stderr = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath("$LogPrefix.stderr.txt")
    $options = @{
        FilePath               = (Resolve-Path $Exe).Path
        PassThru               = $true
        NoNewWindow            = $true
        RedirectStandardError  = $stderr
        RedirectStandardOutput = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath("$LogPrefix.stdout.txt")
    }
    if ($Arguments.Count -gt 0) { $options.ArgumentList = $Arguments }
    $process = Start-Process @options
    $null = $process.Handle # Kept open, so ExitCode is there once it exits
    $processName = [IO.Path]::GetFileNameWithoutExtension($options.FilePath)
}
else {
    $process = Get-Process -Name $Name | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } | Select-Object -First 1
    if ($null -eq $process) { throw "No process '$Name' with a window" }
    $processName = $Name
}

# A failure leaves no started process behind, and shows what it wrote to stderr
trap {
    if ($started -and $null -ne $process) {
        if (-not $process.HasExited) { $process.Kill(); $process.WaitForExit() }
        Write-Output "Stopped; the last lines of $($stderr):"
        Get-Content $stderr -Tail 20 -ErrorAction SilentlyContinue | ForEach-Object { Write-Output "  $_" }
    }
    break
}

$waited = [Diagnostics.Stopwatch]::StartNew()
while ($process.MainWindowHandle -eq [IntPtr]::Zero) {
    if ($process.HasExited) { throw "The process exited (code $($process.ExitCode)) before it opened a window" }
    if ($waited.Elapsed.TotalSeconds -gt 60) { throw 'No window after 60 s' }
    Start-Sleep -Milliseconds 250
    $process.Refresh()
}
Start-Sleep -Milliseconds ([int]($LoadSeconds * 1000))
if ($process.HasExited) { throw "The process exited (code $($process.ExitCode)) while loading" }

$hwnd = $process.MainWindowHandle
$rect = New-Object AegisFly+Rect
[void][AegisFly]::GetClientRect($hwnd, [ref]$rect)
$width = $rect.Right - $rect.Left
$height = $rect.Bottom - $rect.Top
if ($width -le 0 -or $height -le 0) { throw 'The window has no client area (minimized?)' }
$centerX = [int]($width / 2)
$centerY = [int]($height / 2)
$radius = [Math]::Min($width, $height) * $figureScale

function Send-Message([int] $message, [long] $wParam, [long] $lParam) {
    [void][AegisFly]::PostMessageW($hwnd, [uint32]$message, [IntPtr]$wParam, [IntPtr]$lParam)
}

# Client coordinates in the low and high words, as MAKELPARAM packs them
function Get-Point([int] $x, [int] $y) {
    return [long](($y -shl 16) -bor ($x -band 0xFFFF))
}

# GLFW reads the key from the scan code in bits 16-23; a key-up also sets the previous-state and transition bits
function Send-Key([int] $message, [string] $key) {
    $virtualKey = [int][char]$key
    $scanCode = [long][AegisFly]::MapVirtualKeyW([uint32]$virtualKey, $MAPVK_VK_TO_VSC)
    $lParam = 1 -bor ($scanCode -shl 16)
    if ($message -eq $WM_KEYUP) { $lParam = $lParam -bor (3L -shl 30) }
    Send-Message $message $virtualKey $lParam
}

function Save-Shot([string] $png) {
    & (Join-Path $PSScriptRoot 'capture-window.ps1') -Name $processName -Png $png -Seconds 0
}

$shotsLeft = New-Object 'Collections.Generic.Queue[double]'
$Shots | Sort-Object | ForEach-Object { $shotsLeft.Enqueue($_) }
if ($shotsLeft.Count -gt 0) { Save-Shot "$ShotPrefix-start.png" }

$cursor = New-Object AegisFly+Point
if ($TakeMouse) {
    # On top without the focus, so the cursor is over this window and GLFW sends no mouse-leave
    [void][AegisFly]::GetCursorPos([ref]$cursor)
    [void][AegisFly]::SetWindowPos($hwnd, $HWND_TOPMOST, 0, 0, 0, 0, $SWP_NOSIZE_NOMOVE_NOACTIVATE)
    $middle = New-Object AegisFly+Point
    $middle.X = $centerX
    $middle.Y = $centerY
    [void][AegisFly]::ClientToScreen($hwnd, [ref]$middle)
    [void][AegisFly]::SetCursorPos($middle.X, $middle.Y)
    Start-Sleep -Milliseconds 200
}

Write-Output "Flying for $Seconds s in a $width x $height window$(if ($TakeMouse) { ', with the mouse' })"
try {
    # The editor starts flying on a right click over its viewport. The move and the click in one pass of the window's
    # events: without -TakeMouse, the mouse-leave after the move takes the cursor off the window, and a click after
    # it misses the viewport.
    [AegisFly]::PostClick($hwnd, [uint32]$WM_RBUTTONDOWN, [IntPtr]$MK_RBUTTON, [IntPtr](Get-Point $centerX $centerY))

    $heldKey = $null
    $flight = [Diagnostics.Stopwatch]::StartNew()
    while ($flight.Elapsed.TotalSeconds -lt $Seconds -and -not $process.HasExited) {
        $time = $flight.Elapsed.TotalSeconds
        $key = $keys[[int][Math]::Floor($time / $keySeconds) % $keys.Count]
        if ($key -ne $heldKey) {
            if ($heldKey) { Send-Key $WM_KEYUP $heldKey }
            Send-Key $WM_KEYDOWN $key
            $heldKey = $key
        }
        # Only over the window: otherwise each move ends in a mouse-leave, and with the focus ImGui then reads the
        # real cursor, so the camera would turn in jumps between the two
        if ($TakeMouse) {
            $angle = 2.0 * [Math]::PI * $time / $figureSeconds
            $x = [int]($centerX + $radius * [Math]::Sin($angle))
            $y = [int]($centerY + $radius * [Math]::Sin(2.0 * $angle) / 2.0)
            Send-Message $WM_MOUSEMOVE $MK_RBUTTON (Get-Point $x $y)
        }

        if ($shotsLeft.Count -gt 0 -and $time -ge $shotsLeft.Peek()) {
            $shot = $shotsLeft.Dequeue()
            Save-Shot "$ShotPrefix-$($shot)s.png"
        }
        Start-Sleep -Milliseconds 16
    }
    if ($heldKey) { Send-Key $WM_KEYUP $heldKey }
    Send-Message $WM_RBUTTONUP 0 (Get-Point $centerX $centerY)
    Start-Sleep -Milliseconds 200
}
finally {
    if ($TakeMouse) {
        [void][AegisFly]::SetCursorPos($cursor.X, $cursor.Y)
        if (-not $process.HasExited) { [void][AegisFly]::SetWindowPos($hwnd, $HWND_NOTOPMOST, 0, 0, 0, 0, $SWP_NOSIZE_NOMOVE_NOACTIVATE) }
    }
}
if ($process.HasExited) { throw "The process exited (code $($process.ExitCode)) during the flight" }
Send-Message $WM_CLOSE 0 0
Write-Output "Flew for $([Math]::Round($flight.Elapsed.TotalSeconds, 1)) s; closing the window"

if (-not $process.WaitForExit(10000)) {
    Write-Warning 'Still open after 10 s (an unsaved-changes prompt?): killing it'
    $process.Kill()
    $process.WaitForExit()
}
if (-not $started) { exit 0 }
$failed = $false
$errors = @(Select-String -Path $stderr -Pattern '^\[error\]' | ForEach-Object { $_.Line })
if ($errors.Count -gt 0) {
    Write-Output "$($errors.Count) [error] lines in $($stderr):"
    $errors | Select-Object -First 20 | ForEach-Object { Write-Output "  $_" }
    $failed = $true
}
if ($process.ExitCode -ne 0) {
    Write-Output "The process exited with code $($process.ExitCode)"
    $failed = $true
}
if ($failed) { exit 1 }
exit 0
