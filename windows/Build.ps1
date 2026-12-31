[CmdletBinding()]
param([string]$WindowsSdk = '10.0.22000.0', [string]$Toolset = 'v143', [string]$MSBuildPath, [switch]$OriginalOnly, [switch]$GuiOnly)
$ErrorActionPreference = 'Stop'
if ($OriginalOnly -and $GuiOnly) { throw 'Choose a single build target.' }
$root = Split-Path -Parent $PSScriptRoot
$pj = Join-Path $root 'third_party\pjproject'
$projectDir = Join-Path $pj 'pjsip-apps\build'
$original = Join-Path $projectDir 'pjsua.vcxproj'
$logs = Join-Path $root 'logs'
$release = Join-Path $root 'release'
New-Item -ItemType Directory -Force -Path $logs, $release | Out-Null

if (!$MSBuildPath) {
    $vswhere = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Install Visual Studio Desktop development with C++ and a Windows SDK.' }
    $MSBuildPath = Join-Path $vs 'MSBuild\Current\Bin\amd64\MSBuild.exe'
}

$siteConfig = Join-Path $pj 'pjlib\include\pj\config_site.h'
$siteText = '#include <pj/config_site_sample.h>'
if (!(Test-Path -LiteralPath $siteConfig)) {
    Set-Content -LiteralPath $siteConfig -Encoding ascii -Value $siteText
}
if ((Get-Content -LiteralPath $siteConfig -Raw).Trim() -ne $siteText) {
    throw 'config_site.h differs from the Windows configuration. Build from the supplied clean source archive.'
}

function Invoke-Build([string]$Project, [string]$LogName, [string]$Target = 'Build') {
    $fileLog = Join-Path $logs "$LogName.log"
    $console = Join-Path $logs "$LogName-console.log"
    $settings = "Configuration=Release-Static;Platform=x64;PlatformToolset=$Toolset;WindowsTargetPlatformVersion=$WindowsSdk"
    & $MSBuildPath $Project "/t:$Target" /m:1 /nr:false /nologo "/p:$settings" /verbosity:minimal "/flp:logfile=$fileLog;verbosity=normal" *> $console
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $console -Tail 28 | Write-Host
        throw "$LogName build failed with exit code $LASTEXITCODE. See $fileLog"
    }
}

if (!$GuiOnly) {
    Invoke-Build (Join-Path $pj 'pjproject-vs14.sln') 'pjsua-build' 'pjsua'
    $binary = Get-Item -LiteralPath (Join-Path $pj 'pjsip-apps\bin\pjsua-x86_64-x64-vc14-Release-Static.exe')
    Copy-Item -LiteralPath $binary.FullName -Destination (Join-Path $release 'pjsua.exe') -Force
}
if ($OriginalOnly) { return }

# Reuse the shipped PJSUA compiler/linker settings and project reference.
# Generate beside pjsua.vcxproj so its relative props and dependencies resolve.
[xml]$xml = Get-Content -LiteralPath $original -Raw
$ns = [Xml.XmlNamespaceManager]::new($xml.NameTable)
$ns.AddNamespace('m', $xml.DocumentElement.NamespaceURI)
function Node([Xml.XmlNode]$Parent, [string]$Name, [string]$Value = '') {
    $element = $xml.CreateElement($Name, $xml.DocumentElement.NamespaceURI)
    $element.InnerText = $Value
    [void]$Parent.AppendChild($element)
    return $element
}
foreach ($item in @($xml.SelectNodes('/m:Project/m:ItemGroup/m:ClCompile | /m:Project/m:ItemGroup/m:ClInclude | /m:Project/m:ItemGroup/m:None | /m:Project/m:ItemGroup/m:ResourceCompile', $ns))) {
    [void]$item.ParentNode.RemoveChild($item)
}
$xml.SelectSingleNode('//m:ProjectGuid', $ns).InnerText = '{0E18392C-23DB-4A6E-8750-C686FC48CDF9}'
$targetImport = $xml.SelectSingleNode('/m:Project/m:Import[contains(@Project, "Microsoft.Cpp.targets")]', $ns)
$properties = Node $xml.DocumentElement 'PropertyGroup'
$compileLink = Node $xml.DocumentElement 'ItemDefinitionGroup'
$sources = Node $xml.DocumentElement 'ItemGroup'
foreach ($item in @($properties, $compileLink, $sources)) {
    [void]$xml.DocumentElement.InsertBefore($item, $targetImport)
}
[void](Node $properties 'OutDir' "$release\")
[void](Node $properties 'IntDir' "$(Join-Path $root 'build\gui')\")
[void](Node $properties 'TargetName' 'BSipPhone')
$cl = Node $compileLink 'ClCompile'
[void](Node $cl 'LanguageStandard' 'stdcpp17')
[void](Node $cl 'AdditionalOptions' '/utf-8 %(AdditionalOptions)')
[void](Node $cl 'AdditionalIncludeDirectories' '..\..\..\..\handoff_A;%(AdditionalIncludeDirectories)')
$link = Node $compileLink 'Link'
[void](Node $link 'SubSystem' 'Windows')
[void](Node $link 'OutputFile' '$(OutDir)$(TargetName)$(TargetExt)')
[void](Node $link 'ProgramDatabaseFile' '$(IntDir)$(TargetName).pdb')
[void](Node $cl 'BrowseInformation' 'false')
[void](Node $link 'AdditionalDependencies' 'Comctl32.lib;Shell32.lib;%(AdditionalDependencies)')
foreach ($relativePath in @('..\..\..\..\windows\phone.cpp', '..\..\..\..\handoff_A\voip.c')) {
    $item = Node $sources 'ClCompile'
    $item.SetAttribute('Include', $relativePath)
}
$guiProject = Join-Path $projectDir 'BSipPhone.vcxproj'
$xml.Save($guiProject)
Invoke-Build $guiProject 'gui-build'


