/**
  Copyright (C) DuoWoA authors. All rights reserved.
  Copyright (C) Microsoft Corporation. All rights reserved.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/PcdLib.h>
#include <Library/DebugLib.h>
#include <Library/AcpiTableUpdateLib.h>
#include <Library/DeviceBootManagerLib.h>
#include <Library/PlatformBootManagerLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/SecureBootHandlerLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/MsBootOptionsLib.h>
#include <Library/BootGraphicsLib.h>
#include <Library/BootGraphics.h>
#include <Library/PrintLib.h>
#include <Library/DevicePathLib.h>
#include <Library/UefiLib.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/LoadedImage.h>
#include <Guid/GlobalVariable.h>

#include <Configuration/BootDevices.h>

#include "BootManager.h"

//
// Global Variables
//
STATIC UINTN XPos = 0;
STATIC UINTN YPos = 0;

//
// BDS Combo Message
//
STATIC CONST CHAR8 *ComboMessage = "[Volume Up] Boot Manager";

//
// EFI_EVENT_GROUP_READY_TO_BOOT (7CE88FB3-4BD7-4679-87A8-A8D8DEE50D2B)
// Defined by UEFI spec / MdePkg Guid/EventGroup.h gEfiEventReadyToBootGuid.
//
STATIC CONST EFI_GUID  mWoaReadyToBootGuid = {
  0x7ce88fb3, 0x4bd7, 0x4679, { 0x87, 0xa8, 0xa8, 0xd8, 0xde, 0xe5, 0x0d, 0x2b }
};

VOID
EFIAPI
PlatformBootManagerBeforeConsole ()
{
  // Signal End Of DXE
  EfiEventGroupSignal (&gEfiEndOfDxeEventGroupGuid);

  // Dispatch Deferred Images
  EfiBootManagerDispatchDeferredImages ();

  //
  // [woa] Skip the MsBootPolicy/USB-storage FV boot options. BDS will auto-enumerate
  // the SimpleFileSystem handles (see EfiBootManagerRefreshAllBootOption below) and
  // boot \EFI\BOOT\BOOTAA64.EFI directly (pure BDS bring-up path for Windows/WinPE).
  //
  // MsBootOptionsLibRegisterDefaultBootOptions ();

  // Register Console Variables
  EfiBootManagerUpdateConsoleVariable (ConIn,  (EFI_DEVICE_PATH_PROTOCOL *)&KeypadDevicePath,  NULL);
  EfiBootManagerUpdateConsoleVariable (ConOut, (EFI_DEVICE_PATH_PROTOCOL *)&DisplayDevicePath, NULL);
  EfiBootManagerUpdateConsoleVariable (ErrOut, (EFI_DEVICE_PATH_PROTOCOL *)&DisplayDevicePath, NULL);

  // Execute Secondary Before Console
  DeviceBootManagerBeforeConsole (NULL, NULL);
}

VOID
PostGopSetup (OUT EFI_GRAPHICS_OUTPUT_PROTOCOL **GopProtocol)
{
  EFI_STATUS                    Status;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *LocalGopProtocol;

  // Verify Parameters
  if (GopProtocol == NULL) {
    return;
  }

  // Locate GOP Protocol
  Status = gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID *)&LocalGopProtocol);
  if (EFI_ERROR (Status) && Status != EFI_UNSUPPORTED) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Locate GOP Protocol from Handle! Status = %r\n", __FUNCTION__, Status));
    return;
  }

  // Check Status
  if (Status == EFI_UNSUPPORTED) {
    // Locate GOP Protocol
    Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID *)&LocalGopProtocol);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_ERROR, "%a: Failed to Locate GOP Protocol! Status = %r\n", __FUNCTION__, Status));
      return;
    }

    // Install GOP Protocol
    Status = gBS->InstallProtocolInterface (&gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, EFI_NATIVE_INTERFACE, LocalGopProtocol);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_ERROR, "%a: Failed to Install GOP Protocol onto \"ConsoleOutHandle\"! Status = %r\n", __FUNCTION__, Status));
    }
  }

  // Pass GOP Protocol
  *GopProtocol = LocalGopProtocol;
}

STATIC
VOID
WoaFillScreen (
  IN UINT8  R,
  IN UINT8  G,
  IN UINT8  B
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Pixel;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop)) ||
      (Gop == NULL) || (Gop->Mode == NULL) || (Gop->Mode->Info == NULL))
  {
    return;
  }

  Pixel.Blue     = B;
  Pixel.Green    = G;
  Pixel.Red      = R;
  Pixel.Reserved = 0;
  Gop->Blt (
         Gop,
         &Pixel,
         EfiBltVideoFill,
         0,
         0,
         0,
         0,
         Gop->Mode->Info->HorizontalResolution,
         Gop->Mode->Info->VerticalResolution,
         0
         );
}

STATIC
VOID
WoaHoldScreen (
  IN UINT8  R,
  IN UINT8  G,
  IN UINT8  B
  )
{
  WoaFillScreen (R, G, B);
  for ( ; ; ) {
    gBS->Stall (1000 * 1000);
  }
}

STATIC
VOID
WoaDirectBoot (
  VOID
  )
{
  EFI_STATUS                       Status;
  EFI_HANDLE                      *Handles = NULL;
  UINTN                            HandleCount = 0;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL               *Root;
  EFI_FILE_PROTOCOL               *File;
  EFI_DEVICE_PATH_PROTOCOL        *FilePath;
  EFI_HANDLE                       ImageHandle;
  UINTN                            ExitDataSize;
  CHAR16                          *ExitData;
  CHAR16                          *BootPath = L"\\EFI\\BOOT\\BOOTAA64.EFI";

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &HandleCount, &Handles);
  AsciiPrint ("[woa] SFS handles: %r count=%u\n", Status, (UINT32)HandleCount);
  if (EFI_ERROR (Status) || HandleCount == 0) {
    WoaHoldScreen (200, 0, 0);      // red: no SimpleFileSystem handles
    return;
  }

  WoaFillScreen (220, 220, 220);    // white: SFS handles exist
  gBS->Stall (10 * 1000 * 1000);

  for (Index = 0; Index < HandleCount; Index++) {
    Root = NULL;
    File = NULL;
    Status = gBS->HandleProtocol (Handles[Index], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
    if (EFI_ERROR (Status)) {
      continue;
    }

    Status = Fs->OpenVolume (Fs, &Root);
    if (EFI_ERROR (Status)) {
      AsciiPrint ("[woa] FS[%u] OpenVolume: %r\n", (UINT32)Index, Status);
      continue;
    }

    Status = Root->Open (Root, &File, BootPath, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR (Status)) {
      AsciiPrint ("[woa] FS[%u] no BOOTAA64.EFI (%r)\n", (UINT32)Index, Status);
      Root->Close (Root);
      continue;
    }
    File->Close (File);

    AsciiPrint ("[woa] FS[%u] has BOOTAA64.EFI, loading...\n", (UINT32)Index);
    WoaFillScreen (200, 0, 200);    // magenta: found BOOTAA64.EFI
    gBS->Stall (10 * 1000 * 1000);
    FilePath = FileDevicePath (Handles[Index], BootPath);
    if (FilePath == NULL) {
      AsciiPrint ("[woa] FileDevicePath failed\n");
      Root->Close (Root);
      continue;
    }

    {
      EFI_BOOT_MANAGER_LOAD_OPTION  Opt;
      EFI_STATUS                    St;

      EfiBootManagerInitializeLoadOption (
        &Opt,
        LoadOptionNumberUnassigned,
        LoadOptionTypeBoot,
        LOAD_OPTION_ACTIVE,
        L"Windows PE (liuqin)",
        FilePath,
        NULL,
        0
        );
      St = EfiBootManagerAddLoadOptionVariable (&Opt, (UINTN)0);
      AsciiPrint ("[woa] AddLoadOptionVariable: %r\n", St);
      if (!EFI_ERROR (St)) {
        UINT16  Cur = (UINT16)Opt.OptionNumber;
        St = gRT->SetVariable (
                    L"BootCurrent",
                    &gEfiGlobalVariableGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (Cur),
                    &Cur
                    );
        AsciiPrint ("[woa] set BootCurrent=%u: %r\n", Cur, St);
      }
    }

    ImageHandle = NULL;
    Status = gBS->LoadImage (TRUE, gImageHandle, FilePath, NULL, 0, &ImageHandle);
    AsciiPrint ("[woa] LoadImage: %r\n", Status);
    if (!EFI_ERROR (Status)) {
      EFI_LOADED_IMAGE_PROTOCOL *SelfImage = NULL;
      EFI_LOADED_IMAGE_PROTOCOL *BootImage = NULL;
      EFI_ALLOCATE_PAGES         AllocBefore;
      EFI_ALLOCATE_PAGES         AllocAfter;

      WoaFillScreen (255, 105, 180);  // pink: LoadImage OK, about to start boot manager
      gBS->Stall (10 * 1000 * 1000);
      // [woa-diag] Print image bases so an exception PC can be attributed to a module.
      gBS->HandleProtocol (gImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&SelfImage);
      gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&BootImage);
      gST->ConOut->SetCursorPosition (gST->ConOut, 0, 0);
      AsciiPrint ("[woa] BdsDxe base=%p size=%x\n", SelfImage ? SelfImage->ImageBase : NULL, SelfImage ? SelfImage->ImageSize : 0);
      AsciiPrint ("[woa] BOOTAA64 base=%p size=%x\n", BootImage ? BootImage->ImageBase : NULL, BootImage ? BootImage->ImageSize : 0);
      AsciiPrint ("[woa] gBS=%p Alloc=%p EBS=%p\n", gBS, gBS->AllocatePages, gBS->ExitBootServices);
      AllocBefore = gBS->AllocatePages;
      EfiEventGroupSignal ((EFI_GUID *)&mWoaReadyToBootGuid);
      AllocAfter = gBS->AllocatePages;
      AsciiPrint ("[woa] Alloc before=%p after=%p\n", AllocBefore, AllocAfter);
      gBS->Stall (120 * 1000 * 1000);
      gBS->SetWatchdogTimer (0, 0, 0, NULL);
      ExitDataSize = 0;
      ExitData = NULL;
      Status = gBS->StartImage (ImageHandle, &ExitDataSize, &ExitData);
      AsciiPrint ("[woa] StartImage returned: %r\n", Status);
      WoaHoldScreen (200, 200, 0);  // yellow: boot manager returned
    } else {
      WoaHoldScreen (200, 0, 200);  // magenta: LoadImage failed
    }

    Root->Close (Root);
    break;
  }

  if (Index == HandleCount) {
    WoaHoldScreen (255, 128, 0);    // orange: no volume had BOOTAA64.EFI
  }

  if (Handles != NULL) {
    FreePool (Handles);
  }
}

VOID
EFIAPI
PlatformBootManagerAfterConsole ()
{
  EFI_STATUS                    Status      = EFI_SUCCESS;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *GopProtocol = NULL;

  AsciiPrint ("\n[woa] AfterConsole: connecting all...\n");
  EfiBootManagerConnectAll ();
  AsciiPrint ("[woa] refreshing boot options...\n");
  WoaFillScreen (0, 128, 0);        // green: connected
  gBS->Stall (10 * 1000 * 1000);
  EfiBootManagerRefreshAllBootOption ();
  AsciiPrint ("[woa] boot options refreshed\n");
  WoaFillScreen (0, 0, 200);        // blue: refreshed
  gBS->Stall (10 * 1000 * 1000);

  {
    EFI_GUID   TestGuid = { 0x7a1b2c3d, 0x4e5f, 0x6a7b, { 0x8c, 0x9d, 0x0e, 0x1f, 0x2a, 0x3b, 0x4c, 0x5d } };
    UINT32     TestValue = 0x12345678;
    UINT32     ReadValue = 0;
    UINTN      ReadSize = sizeof (ReadValue);
    EFI_STATUS SetStatus;
    EFI_STATUS GetStatus;

    SetStatus = gRT->SetVariable (
                       L"WoaVarTest",
                       &TestGuid,
                       EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE,
                       sizeof (TestValue),
                       &TestValue
                       );
    GetStatus = gRT->GetVariable (L"WoaVarTest", &TestGuid, NULL, &ReadSize, &ReadValue);
    AsciiPrint ("[woa] var test: set=%r get=%r value=%x\n", SetStatus, GetStatus, ReadValue);
    if (!EFI_ERROR (SetStatus) && !EFI_ERROR (GetStatus) && (ReadValue == TestValue)) {
      WoaFillScreen (0, 255, 0);     // bright green: variable services OK
      gBS->Stall (5 * 1000 * 1000);
    } else {
      WoaHoldScreen (128, 64, 0);    // brown: variable services broken
    }
  }

  // Post Setup GOP
  PostGopSetup (&GopProtocol);

  // Display Boot Logo
  Status = DisplayBootGraphic (BG_SYSTEM_LOGO);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Display Boot Logo! Status = %r\n", __FUNCTION__, Status));
  }

  // Register Key Callback
  Status = RegisterKeyCallback ((EFI_DEVICE_PATH_PROTOCOL *)&KeypadDevicePath);
  if (!EFI_ERROR (Status) && GopProtocol != NULL) {
    // Set Screen Resolution
    UINT32 ScreenWidth  = GopProtocol->Mode->Info->HorizontalResolution;
    UINT32 ScreenHeight = GopProtocol->Mode->Info->VerticalResolution;

    // Set Combo Message Position
    XPos = (ScreenWidth - AsciiStrLen (ComboMessage) * EFI_GLYPH_WIDTH) / 2;
    YPos = ScreenHeight * 48 / 50;
  }

  // Execute Secondary After Console
  DeviceBootManagerAfterConsole ();

  AsciiPrint ("[woa] direct boot scan...\n");
  WoaFillScreen (0, 200, 200);      // cyan: direct boot scan start
  gBS->Stall (10 * 1000 * 1000);
  WoaDirectBoot ();
  AsciiPrint ("[woa] After direct boot, returning to BDS\n");
  WoaHoldScreen (128, 128, 128);    // gray: direct boot finished without result
}

VOID
EFIAPI
PlatformBootManagerOnDemandConInConnect ()
{
  // Execute Secondary On Demand
  DeviceBootManagerOnDemandConInConnect ();
}

VOID
EFIAPI
PlatformBootManagerProcessBootCompletion (OUT EFI_BOOT_MANAGER_LOAD_OPTION *BootOption)
{
  return;
}

VOID
EFIAPI
PlatformBootManagerPriorityBoot (IN OUT UINT16 **BootNext)
{
  EFI_STATUS                   Status;
  EFI_BOOT_MANAGER_LOAD_OPTION LoadOption;
  BOOLEAN                      BootManagerFlag;

  // Unregister Key Callback
  UnregisterKeyCallback ();

  // Get Boot Manager Flag
  BootManagerFlag = EnterBootManager ();
  if (BootManagerFlag == FALSE) {
    return;
  }

  // Get Boot Manager Load Option
  Status = MsBootOptionsLibGetBootManagerMenu (&LoadOption, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to get Boot Manager Load Option! Status = %r", __FUNCTION__, Status));
    return;
  }

  // Execute Boot Manager Load Option
  EfiBootManagerBoot           (&LoadOption);
  EfiBootManagerFreeLoadOption (&LoadOption);
}

VOID
EFIAPI
PlatformBootManagerWaitCallback (IN UINT16 TimeoutRemain)
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Color;

  // Verify Combo Message Position
  if (XPos == 0 && YPos == 0) {
    return;
  }

  // Get Timeout Time
  UINT16 Timeout = PcdGet16 (PcdPlatformBootTimeOut);

  // Check Remaining Timeout
  if (TimeoutRemain == Timeout || TimeoutRemain == 0) {
    // Set Draw Color
    UINT8 DrawColor = (TimeoutRemain == Timeout) ? 0xFF : 0x00;

    // Set GOP Draw Color
    Color.Red = Color.Green = Color.Blue = DrawColor;

    // Print Combo Message
    AsciiPrintXY (XPos, YPos, &Color, NULL, ComboMessage);
  }
}

VOID
EFIAPI
PlatformBootManagerUnableToBoot ()
{
  EFI_STATUS Status;

  // Execute Secondary Unable To Boot
  DeviceBootManagerUnableToBoot ();

  // Display No Boot OS Logo
  Status = DisplayBootGraphic (BG_NO_BOOT_OS);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Display No Boot OS Logo! Status = %r\n", __FUNCTION__, Status));
    Print (L"No Operating System Found! Please make sure that an OS is Installed.\n");
  }

  // Wait 10s
  gBS->Stall (10000000);

  // Shutdown
  gRT->ResetSystem (EfiResetShutdown, EFI_SUCCESS, 0, NULL);

  // Do Cpu Dead Loop
  CpuDeadLoop ();
}

VOID
EFIAPI
PlatformBootManagerBdsEntry ()
{
  EFI_STATUS Status;

  // Setup Secure Boot
  Status = SetupSecureBoot ();
  ASSERT_EFI_ERROR (Status);

  // Update ACPI Tables
  UpdateAcpiTables ();

  // Execute Secondary BDS Entry
  DeviceBootManagerBdsEntry ();
}
