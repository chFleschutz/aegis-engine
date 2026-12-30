<#
.SYNOPSIS
    Saves the window of a windowed run as a PNG: what a headless run can't show, such as the editor's
    windowed-only UI (the recovery bar, prompts) or a scene in a window.

.DESCRIPTION
    Windows only (Windows PowerShell 5.1 or later). Starts -Exe with -Arguments, or attaches to the running
    process -Name, waits until it has a window and -Seconds more, then captures the window's client area with
    PrintWindow and PW_RENDERFULLCONTENT (a plain screen copy of a Vulkan window comes out black).

    A started process writes its stderr to <Png>.stderr.txt and its stdout to <Png>.stdout.txt. It is closed
    afterwards (CloseMainWindow, then killed if it is still open after 10 s, behind an unsaved-changes prompt for
    one) unless -KeepOpen. The script then prints the [error] lines of its stderr (validation errors among them)
    and exits 1 if there are any. An attached process is left running. A started process that exits before it
    opens a window fails the script with its exit code and the end of its stderr.

    Run it in the calling PowerShell (& ./tools/capture-window.ps1 ...): `powershell -File` passes -Arguments to the
    script as one comma-joined string. An argument with a space ('Main Camera') is quoted for the process.

    Look at the PNG with an image viewer or your file-reading tool. Paths are relative to the current location.

.EXAMPLE
    tools/capture-window.ps1 -Exe build/windows-clang-debug/games/examples/Examples-Editor.exe -Arguments '--scene','scenes/sponza.scene' -Png sponza.png

.EXAMPLE
    tools/capture-window.ps1 -Name Examples-Editor -Png now.png -Seconds 0
#>
[CmdletBinding(DefaultParameterSetName = 'Start')]
param(
    [Parameter(Mandatory = $true, ParameterSetName = 'Start')] [string] $Exe,
    [Parameter(ParameterSetName = 'Start')] [string[]] $Arguments = @(),
    [Parameter(ParameterSetName = 'Start')] [switch] $KeepOpen,
    [Parameter(Mandatory = $true, ParameterSetName = 'Attach')] [string] $Name,
    [Parameter(Mandatory = $true)] [string] $Png,
    [int] $Seconds = 10
)

$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.Drawing
if (-not ('AegisCapture' -as [type])) {
    Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class AegisCapture
{
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hwnd, out Rect rect);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr hwnd, IntPtr hdc);
    [DllImport("gdi32.dll")] public static extern IntPtr CreateCompatibleDC(IntPtr hdc);
    [DllImport("gdi32.dll")] public static extern IntPtr CreateCompatibleBitmap(IntPtr hdc, int width, int height);
    [DllImport("gdi32.dll")] public static extern IntPtr SelectObject(IntPtr hdc, IntPtr gdiObject);
    [DllImport("gdi32.dll")] public static extern bool DeleteDC(IntPtr hdc);
    [DllImport("gdi32.dll")] public static extern bool DeleteObject(IntPtr gdiObject);
}
'@
}
# Physical pixels: a window that scales with the monitor reports its real size only to a DPI-aware caller
[void][AegisCapture]::SetProcessDPIAware()

$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Png)
$stderr = "$output.stderr.txt"
$started = $PSCmdlet.ParameterSetName -eq 'Start'
if ($started) {
    $options = @{
        FilePath               = (Resolve-Path $Exe).Path
        PassThru               = $true
        NoNewWindow            = $true
        RedirectStandardError  = $stderr
        RedirectStandardOutput = "$output.stdout.txt"
    }
    # Start-Process joins the arguments with spaces and quotes none of them
    if ($Arguments.Count -gt 0) {
        $options.ArgumentList = @($Arguments | ForEach-Object { if ($_ -match '\s' -and $_ -notmatch '^".*"$') { "`"$_`"" } else { $_ } })
    }
    $process = Start-Process @options
    $null = $process.Handle # Keeps the handle open, so ExitCode is still there once the process has exited
}
else {
    $process = Get-Process -Name $Name | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } | Select-Object -First 1
    if ($null -eq $process) { throw "No process '$Name' with a window" }
}

$waited = [Diagnostics.Stopwatch]::StartNew()
# An exited process has no window handle at all (null, not zero), so its exit is checked first
while (-not $process.HasExited -and $process.MainWindowHandle -eq [IntPtr]::Zero) {
    if ($waited.Elapsed.TotalSeconds -gt 60) { throw 'No window after 60 s' }
    Start-Sleep -Milliseconds 250
    $process.Refresh()
}
if ($process.HasExited) {
    $tail = if (Test-Path $stderr) { (Get-Content $stderr -Tail 10) -join "`n" } else { '' }
    throw "The process exited (code $($process.ExitCode)) before it opened a window. The end of $($stderr):`n$tail"
}
Start-Sleep -Seconds $Seconds

$hwnd = $process.MainWindowHandle
$rect = New-Object AegisCapture+Rect
[void][AegisCapture]::GetClientRect($hwnd, [ref]$rect)
$width = $rect.Right - $rect.Left
$height = $rect.Bottom - $rect.Top
if ($width -le 0 -or $height -le 0) { throw 'The window has no client area (minimized?)' }
# A plain GDI bitmap, not Graphics.GetHdc: that one marks untouched pixels with the color (13, 11, 12) and turns every
# pixel the window draws in it black (transparent, with an alpha channel)
$screen = [AegisCapture]::GetDC([IntPtr]::Zero)
$hdc = [AegisCapture]::CreateCompatibleDC($screen)
$pixels = [AegisCapture]::CreateCompatibleBitmap($screen, $width, $height)
[void][AegisCapture]::ReleaseDC([IntPtr]::Zero, $screen)
$previous = [AegisCapture]::SelectObject($hdc, $pixels)
$printed = [AegisCapture]::PrintWindow($hwnd, $hdc, 3) # PW_CLIENTONLY | PW_RENDERFULLCONTENT
[void][AegisCapture]::SelectObject($hdc, $previous)
[void][AegisCapture]::DeleteDC($hdc)
if (-not $printed) { [void][AegisCapture]::DeleteObject($pixels); throw 'PrintWindow failed' }
$bitmap = [System.Drawing.Image]::FromHbitmap($pixels)
[void][AegisCapture]::DeleteObject($pixels)
$bitmap.Save($output, [System.Drawing.Imaging.ImageFormat]::Png)
$bitmap.Dispose()
Write-Output "Saved $output ($width x $height)"

if (-not $started) { exit 0 }
if (-not $KeepOpen) {
    [void]$process.CloseMainWindow()
    if (-not $process.WaitForExit(10000)) {
        Write-Warning 'Still open after 10 s (an unsaved-changes prompt?): killing it'
        $process.Kill()
        $process.WaitForExit()
    }
}
$errors = @(Select-String -Path $stderr -Pattern '^\[error\]' | ForEach-Object { $_.Line })
if ($errors.Count -gt 0) {
    Write-Output "$($errors.Count) [error] lines in $($stderr):"
    $errors | Select-Object -First 20 | ForEach-Object { Write-Output "  $_" }
    exit 1
}
exit 0
