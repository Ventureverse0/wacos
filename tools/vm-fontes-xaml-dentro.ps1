# Runs INSIDE AuthUX-Teste VM, as admin. Restores Segoe UI Variable, which native theme
# (vm-windows-mac-dentro.ps1) had zeroed in HKLM\...\Fonts and mapped to SF Pro in FontSubstitutes. Modern Windows
# UI (XAML: Terminal, search, Settings, ShellExperienceHost) depends on it and crashed with 0xc000027b.
# Only Segoe UI Variable comes back; regular Segoe UI stays swapped with SF Pro. Values return to
# Windows 11 default (SegUIVar.ttf; no substitutions). Result in C:\Users\Public\fontes-xaml.txt
#   aplicar | desfazer (zeros and substitutes again, like theme left it)
param([ValidateSet('aplicar', 'desfazer')][string]$Acao = 'aplicar')
$res = 'C:\Users\Public\fontes-xaml.txt'
$r = @("$(Get-Date -Format s) $Acao")
$fk = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Fonts'
$sk = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\FontSubstitutes'
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Fnt {
  [DllImport("gdi32.dll", CharSet=CharSet.Unicode)] public static extern int AddFontResourceW(string f);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint t, out IntPtr r);
  public static void Avisar() { IntPtr r; SendMessageTimeoutW((IntPtr)0xffff, 0x001D, IntPtr.Zero, IntPtr.Zero, 2, 2000, out r); }
}
'@
try {
    if ($Acao -eq 'aplicar') {
        # 1) Fonts: "Segoe UI Variable*" values return to filename
        $props = (Get-Item $fk).Property | Where-Object { $_ -like 'Segoe UI Variable*' }
        if (-not $props) { $props = @('Segoe UI Variable (TrueType)') }
        foreach ($n in $props) {
            $atual = (Get-ItemProperty $fk).$n
            $old = 'SegUIVar.ttf'   # Segoe UI Variable file in Windows 11 (default value of this key)
            if (-not (Test-Path "C:\Windows\Fonts\$old")) { $r += "Fonts '$n': file $old doesn't exist in C:\Windows\Fonts; didn't change"; continue }
            Set-ItemProperty $fk -Name $n -Value $old
            $c = [Fnt]::AddFontResourceW("C:\Windows\Fonts\$old")
            $r += "Fonts '$n': '$atual' -> '$old' (loaded now: $c)"
        }
        # 2) FontSubstitutes: Segoe UI Variable substitutions removed (or restored to what they were)
        foreach ($n in ((Get-Item $sk).Property | Where-Object { $_ -like 'Segoe UI Variable*' })) {
            $atual = (Get-ItemProperty $sk).$n
            Remove-ItemProperty $sk -Name $n; $r += "FontSubstitutes '$n': '$atual' removed (Windows doesn't have this substitution by default)"
        }
    } else {
        foreach ($n in ((Get-Item $fk).Property | Where-Object { $_ -like 'Segoe UI Variable*' })) { Set-ItemProperty $fk -Name $n -Value ''; $r += "Fonts '$n' zeroed" }
        foreach ($p in @(@('Segoe UI Variable', 'SF Pro Text'), @('Segoe UI Variable Text', 'SF Pro Text'), @('Segoe UI Variable Small', 'SF Pro Text'), @('Segoe UI Variable Display', 'SF Pro Display'))) {
            Set-ItemProperty $sk -Name $p[0] -Value $p[1]; $r += "FontSubstitutes '$($p[0])' -> '$($p[1])'"
        }
    }
    [Fnt]::Avisar()
    $r += 'font change notification sent (WM_FONTCHANGE). Already open programs only see it after reopen; if crashes persist, VM reboot needed.'
} catch { $r += "error: $($_.Exception.Message)" }
$r | Set-Content $res -Encoding utf8