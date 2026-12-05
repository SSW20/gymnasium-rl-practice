# Capture the PIE window (only that window, via PrintWindow) N times.  usage: shot.ps1 <name> [count] [intervalMs] [scale]
param([string]$Name='shot',[int]$Count=1,[int]$Interval=150,[double]$Scale=0.6)
Add-Type -AssemblyName System.Drawing
if(-not ('PW' -as [type])){
Add-Type @'
using System;using System.Text;using System.Runtime.InteropServices;
public class PW{public delegate bool CB(IntPtr h,IntPtr l);
[DllImport("user32.dll")]public static extern bool EnumWindows(CB cb,IntPtr l);
[DllImport("user32.dll")]public static extern int GetWindowText(IntPtr h,StringBuilder s,int n);
[DllImport("user32.dll")]public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out RECT r);
[DllImport("user32.dll")]public static extern bool PrintWindow(IntPtr h,IntPtr dc,uint f);
[DllImport("user32.dll")]public static extern bool SetProcessDPIAware();
public struct RECT{public int L,T,R,B;}
public static IntPtr Find(string part){IntPtr found=IntPtr.Zero;EnumWindows((h,l)=>{if(!IsWindowVisible(h))return true;var sb=new StringBuilder(256);GetWindowText(h,sb,256);if(sb.ToString().Contains(part)){found=h;return false;}return true;},IntPtr.Zero);return found;}}
'@}
# Physical pixels: without this, at 125% display scaling the window rect is the scaled-down size and only the top-left 80% is kept.
[PW]::SetProcessDPIAware()|Out-Null
$h=[PW]::Find('NetMode')
if($h -eq [IntPtr]::Zero){'no PIE window';exit 1}
$out='E:\EL\RL_UNREAL\Saved\DuelShots'
for($i=0;$i -lt $Count;$i++){
  $r=New-Object PW+RECT;[PW]::GetWindowRect($h,[ref]$r)|Out-Null
  $b=New-Object System.Drawing.Bitmap ($r.R-$r.L),($r.B-$r.T);$g=[System.Drawing.Graphics]::FromImage($b);$dc=$g.GetHdc();[PW]::PrintWindow($h,$dc,2)|Out-Null;$g.ReleaseHdc($dc)
  $w=[int]($b.Width*$Scale);$hh=[int]($b.Height*$Scale);$s=New-Object System.Drawing.Bitmap $w,$hh;$g2=[System.Drawing.Graphics]::FromImage($s);$g2.DrawImage($b,0,0,$w,$hh)
  $f="$out\$Name"+"_"+$i.ToString('00')+'.png';$s.Save($f);$f
  if($i -lt $Count-1){Start-Sleep -Milliseconds $Interval}
}
