param([string]$Root)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
[Windows.Forms.Application]::EnableVisualStyles()
$a=[Reflection.Assembly]::LoadFrom("$Root/dist/SpotifyRadioSetup-experimental.exe")
$t=$a.GetType('Setup')
$fields=[Reflection.BindingFlags]'Instance,NonPublic'
$form=[Activator]::CreateInstance($t)
try{
 $form.StartPosition=[Windows.Forms.FormStartPosition]::Manual
 $form.Location=[Drawing.Point]::new(-1800,40)
 $form.Show()
 $example='C:\Games\Larp'
 $t.GetField('root',$fields).GetValue($form).Text=$example
 $t.GetField('game',$fields).GetValue($form).Text='C:\Games\Game'
 $layout=[Activator]::CreateInstance($a.GetType('Layout'))
 $layout.root=$example
 $layout.mods="$example\bin\mods"
 $layout.installed=$true
 $layout.viceHook=$true
 $t.GetField('layout',$fields).SetValue($form,$layout)
 $lang=$t.GetField('language',$fields).GetValue($form)
 foreach($index in 0,1){
  $lang.SelectedIndex=$index
  $null=$t.GetMethod('Translate',$fields).Invoke($form,@())
  $form.CreateControl()
  $form.PerformLayout()
  $bmp=[Drawing.Bitmap]::new($form.Width,$form.Height)
  try { $form.DrawToBitmap($bmp,[Drawing.Rectangle]::new(0,0,$bmp.Width,$bmp.Height))
        $bmp.Save("$Root/preview-$index.png",[Drawing.Imaging.ImageFormat]::Png) }
  finally { $bmp.Dispose() }
 }
}finally{$form.Dispose()}
