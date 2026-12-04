; Exercises the production wizard include with a disposable payload.
#ifndef HanLinProduct
  #error Define HanLinProduct with run-harness.ps1.
#endif
#ifndef HarnessRoot
  #error Define HarnessRoot with run-harness.ps1.
#endif
#define SetupIntroZh "检查寒淋安装向导的目录选择。"
#define SetupIntroEn "Check the HanLin setup destination."

#include "..\Brand\HanLinWizard.iss"

[Setup]
SourceDir=..
AppId=HanLin-Wizard-Probe-{#HanLinProduct}
AppVersion=1.0
DefaultDirName={#HarnessRoot}\default
UsePreviousAppDir=no
PrivilegesRequired=lowest
Uninstallable=no
CreateUninstallRegKey=no
OutputDir={#HarnessRoot}
OutputBaseFilename=Wizard-{#HanLinProduct}
VersionInfoProductName=HanLin Wizard Probe
VersionInfoDescription=HanLin Wizard Probe

[Files]
Source: "{#HarnessRoot}\package.txt"; DestDir: "{app}"; Flags: ignoreversion
