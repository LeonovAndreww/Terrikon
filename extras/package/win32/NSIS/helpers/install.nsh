; The in-app update is silent too, but somebody is waiting for its result.
; Only a plain /S has nobody to answer a message box.
!macro RetryOrStop TEXT RETRY
  ${IfNot} ${Silent}
  ${OrIf} $PerformUpdate == 1
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION|MB_SETFOREGROUND|MB_TOPMOST "${TEXT}" IDRETRY ${RETRY}
  ${EndIf}
  SetErrorLevel 2
  Quit
!macroend

; Never report a successful silent installation after a failed payload write.
!macro RequireUpdateWrite
  ${If} ${Silent}
  ${AndIf} ${Errors}
    ${If} $PerformUpdate == 1
      MessageBox MB_OK|MB_ICONSTOP|MB_SETFOREGROUND|MB_TOPMOST "$(MessageBox_InstallIncomplete)"
    ${EndIf}
    SetErrorLevel 2
    Quit
  ${EndIf}
!macroend

;;;;;;;;;;;;;;;
; 4. Logging  ;
;;;;;;;;;;;;;;;

; Entries between these lines were written by a setup that logs only its own
; files. Other lines come from setups that logged everything they found.
!define LOG_BEGIN ";Terrikon setup files"
!define LOG_END ";end"

!macro OpenUninstallLog
  ClearErrors
  FileOpen $UninstallLog "$INSTDIR\uninstall.log" a
  !insertmacro RequireUpdateWrite
  FileSeek $UninstallLog 0 END
!macroend

!macro CloseUninstallLog
  FileClose $UninstallLog
  SetFileAttributes "$INSTDIR\uninstall.log" HIDDEN
!macroend

; The rest works on log entries, in the setup and in the uninstaller.
!macro LogEntryFunctions UN

; $R1: 1 if $R0 names one file below the program folder, whatever the log says
Function ${UN}CheckLogEntry
  Push $0
  Push $1
  StrCpy $0 0
  StrCpy $R1 0
  loop:
    StrCpy $1 $R0 2 $0
    StrCmp $1 "" valid
    StrCmp $1 ".." done
    StrCpy $1 $1 1
    StrCmp $1 "*" done
    StrCmp $1 "?" done
    StrCmp $1 ":" done
    IntOp $0 $0 + 1
    Goto loop
  valid:
    StrCpy $R1 1
  done:
  Pop $1
  Pop $0
FunctionEnd

; Remove the folders that the deleted file $R0 leaves empty. Other empty
; folders are not ours, and RMDir would remove a junction to a full folder.
Function ${UN}RemoveEmptyParents
  Push $0
  Push $1
  Push $2
  StrCpy $0 0
  links:
    StrCpy $1 $R0 1 $0
    StrCmp $1 "" folders
    IntOp $0 $0 + 1
    StrCmp $1 "\" 0 links
    IntOp $1 $0 - 1
    StrCpy $2 $R0 $1
    StrCpy $2 "$INSTDIR\$2"
    System::Call 'kernel32::GetFileAttributesW(w r2) i .r1'
    IntOp $1 $1 & 0x400 ; FILE_ATTRIBUTE_REPARSE_POINT, also set if it is gone
    StrCmp $1 0 links done
  folders:
    StrCpy $1 $R0
  next:
    StrCpy $2 $1 1 -1
    StrCpy $1 $1 -1
    StrCmp $1 "" done
    StrCmp $2 "\" 0 next
    ClearErrors
    RMDir "$INSTDIR\$1"
    IfErrors done next
  done:
  ClearErrors
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

; Not a junction: RMDir would remove it even if files are left behind it.
Function ${UN}RemoveInstallFolder
  System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR") i .r0'
  IntOp $0 $0 & 0x400
  ${If} $0 == 0
    RMDir "$INSTDIR"
  ${EndIf}
FunctionEnd

!macroend
!insertmacro LogEntryFunctions ""
!insertmacro LogEntryFunctions "un."

; $R0: 1 if another program is installed in $INSTDIR. Setup would replace its
; files and its uninstaller. VLC has many files of the same names.
Function CheckInstallFolder
  StrCpy $R0 0
  ${If} $PreviousVersion != ""
  ${AndIf} $PreviousInstallDir == $INSTDIR
    Return
  ${EndIf}
  ${If} ${FileExists} "$INSTDIR\vlc.exe"
    StrCpy $R0 1
  ${ElseIf} ${FileExists} "$INSTDIR\terrikon.exe"
    Return ; an installation that is no longer registered
  ${ElseIf} ${FileExists} "$INSTDIR\uninstall.log"
    ; An interrupted first installation leaves our log and no registration.
    FileOpen $0 "$INSTDIR\uninstall.log" r
    FileRead $0 $1
    FileClose $0
    ${If} $1 != "${LOG_BEGIN}$\r$\n"
      StrCpy $R0 1
    ${EndIf}
  ${Else}
    ; A program of somebody else, whatever it is
    FindFirst $0 $1 "$INSTDIR\*.exe"
    ${DoWhile} $1 != ""
      ${If} $1 != "uninstall.exe"
      ${AndIf} $1 != "vlc-cache-gen.exe"
      ${AndIf} $1 != "vlc-preparser.exe"
        StrCpy $R0 1
      ${EndIf}
      FindNext $0 $1
    ${Loop}
    FindClose $0
    ; An uninstaller up to terrikon.7 may have left files of the same names as
    ; those of VLC, but only in the default folder they are likely to be ours.
    ${If} $INSTDIR != "${DEFAULT_FOLDER}"
      ${If} ${FileExists} "$INSTDIR\unins*.exe"
      ${OrIf} ${FileExists} "$INSTDIR\libvlc.dll"
        StrCpy $R0 1
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ClearErrors
FunctionEnd

; Read the log up to the next file that a Terrikon setup installed.
; $R0: its name, empty at the end. $R2: 1 between LOG_BEGIN and LOG_END, 2 after
; LOG_END. Without LOG_END the rest of the log could not be read, or it comes
; from an old setup: go on with the names that this setup knows.
Function NextInstalledFile
  next:
    ClearErrors
    FileRead $UninstallLog $R0
    IfErrors end
    Push $R0
    Call TrimNewLines
    Pop $R0
    StrCmp $R0 "" next
    StrCmp $R0 "${LOG_BEGIN}" 0 +3
      StrCpy $R2 1
      Goto next
    StrCmp $R0 "${LOG_END}" 0 +3
      StrCpy $R2 2
      Goto next
    StrCmp $R2 1 0 unmarked
      Call CheckLogEntry
      StrCmp $R1 1 found next
  unmarked:
    StrCpy $R1 $R0 "" -2
    StrCmp $R1 "=1" 0 +2 ; a line of files.ini
      StrCpy $R0 $R0 -2
    ReadINIStr $R1 "$PLUGINSDIR\files.ini" "files" "$R0"
    StrCmp $R1 1 found
    ReadINIStr $R1 "$PLUGINSDIR\files.ini" "earlier" "$R0"
    StrCmp $R1 1 found next
  end:
    StrCmp $R2 2 known
      StrCpy $R2 2
      FileClose $UninstallLog
      FileOpen $UninstallLog "$PLUGINSDIR\files.ini" r
      Goto next
  known:
    StrCpy $R0 ""
  found:
    ClearErrors
FunctionEnd

; The registered installation, or files that its uninstaller could not delete.
; Without our first line it may be the uninstall.log of another program.
Function OpenOldLog
  StrCpy $R2 0
  SetErrors
  ${If} $PreviousVersion != ""
  ${AndIf} $PreviousInstallDir == $INSTDIR
    ClearErrors
    FileOpen $UninstallLog "$INSTDIR\uninstall.log" r
    ${If} ${Errors} ; lost: look for the files that Terrikon is known to have
      StrCpy $R2 2
      ClearErrors
      FileOpen $UninstallLog "$PLUGINSDIR\files.ini" r
    ${EndIf}
  ${Else}
    ClearErrors
    FileOpen $UninstallLog "$INSTDIR\uninstall.log" r
    ${IfNot} ${Errors}
      FileRead $UninstallLog $R0
      ${If} $R0 == "${LOG_BEGIN}$\r$\n"
        StrCpy $R2 1
        ClearErrors
      ${Else}
        FileClose $UninstallLog
        SetErrors
      ${EndIf}
    ${EndIf}
  ${EndIf}
FunctionEnd

; Check that $R0 can be replaced and add its size to $R3, in KB.
Function CheckWritable
  retry:
    StrCpy $R4 0
  try:
    IfFileExists "$INSTDIR\$R0" 0 done
    ClearErrors
    FileOpen $0 "$INSTDIR\$R0" a
    IfErrors 0 opened
    ; Not in the way of a replacement, and set on files copied from a disc
    SetFileAttributes "$INSTDIR\$R0" NORMAL
    IntOp $R4 $R4 + 1
    IntCmp $R4 12 failed
    Sleep 250 ; a virus scanner lets go soon
    Goto try
  failed:
    !insertmacro RetryOrStop "$(MessageBox_FileInUse)" retry
  opened:
    FileSeek $0 0 END $1
    FileClose $0
    IntOp $1 $1 / 1024
    IntOp $R3 $R3 + $1
  done:
FunctionEnd

; Is there room for $1 KB in the folder $0? Sets $2 to 0 if there is not.
Function CheckFreeSpace
  StrCpy $2 1
  System::Call 'kernel32::GetDiskFreeSpaceExW(w r0, *l .r3, p 0, p 0) i .r4'
  ${If} $4 != 0
    System::Int64Op $3 / 1024
    Pop $3
    System::Int64Op $3 < $1
    Pop $4
    ${If} $4 == 1
      StrCpy $2 0
    ${EndIf}
  ${EndIf}
FunctionEnd

; Stop before anything is changed when the old files cannot be replaced or the
; new ones would not fit. $R5: size of the new files in KB.
Function CheckBeforeSetup
  StrCpy $R3 0
  Call OpenOldLog
  ${If} ${Errors} ; not registered, but the files may be there
    StrCpy $R2 2
    ClearErrors
    FileOpen $UninstallLog "$PLUGINSDIR\files.ini" r
    IfErrors space
  ${EndIf}
  loop:
    StrCpy $R6 $R2
    Call NextInstalledFile
    StrCmp $R0 "" end
    ${If} $R6 != 2
    ${AndIf} $R2 == 2
      StrCpy $R3 0 ; the packaged list follows, with the same files again
    ${EndIf}
    Call CheckWritable
    Goto loop
  end:
  FileClose $UninstallLog
  StrCpy $R0 "uninstall.log"
  Call CheckWritable
  StrCpy $R0 "uninstall.exe"
  Call CheckWritable

  space:
    ; The payload is one solid archive: NSIS unpacks all of it into %TEMP%.
    IntOp $R4 $R5 + 16384
    IntOp $R3 $R4 - $R3
    ${If} $R3 < 16384
      StrCpy $R3 16384
    ${EndIf}
    ${GetRoot} "$INSTDIR" $R0
    ${GetRoot} "$TEMP" $R1
    ${If} $R0 == $R1
      IntOp $R3 $R3 + $R4
    ${EndIf}
    StrCpy $0 "$TEMP"
    StrCpy $1 $R4
    Call CheckFreeSpace
    ${If} $2 == 1
      StrCpy $0 "$INSTDIR"
      StrCpy $1 $R3
      Call CheckFreeSpace
    ${EndIf}
    ${If} $2 == 0
      IntOp $1 $1 / 1024
      !insertmacro RetryOrStop "$(MessageBox_NotEnoughSpace)" space
    ${EndIf}
  ClearErrors
FunctionEnd

Function RemoveOldFiles
  Call OpenOldLog
  IfErrors done
  FileOpen $R3 "$PLUGINSDIR\left.txt" w
  loop:
    Call NextInstalledFile
    StrCmp $R0 "" end
    Delete "$INSTDIR\$R0"
    ${If} ${FileExists} "$INSTDIR\$R0"
      FileWrite $R3 "$R0$\r$\n" ; still in use, the next setup tries again
    ${Else}
      Call RemoveEmptyParents
    ${EndIf}
    Goto loop
  end:
  FileClose $R3
  FileClose $UninstallLog
  Delete "$INSTDIR\uninstall.log"
  done:
  ClearErrors
FunctionEnd

; Written before the files, so that the uninstaller also cleans up after an
; interrupted installation.
Function RecordFiles
  !insertmacro OpenUninstallLog
  FileWrite $UninstallLog "${LOG_BEGIN}$\r$\n"
  FileOpen $R3 "$PLUGINSDIR\files.ini" r
  FileRead $R3 $R0 ; [files]
  files:
    ClearErrors
    FileRead $R3 $R0
    IfErrors files_end
    StrCpy $R1 $R0 1
    StrCmp $R1 "[" files_end
    StrCpy $R0 $R0 -4 ; =1$\r$\n
    FileWrite $UninstallLog "$R0$\r$\n"
    Goto files
  files_end:
  FileClose $R3
  ClearErrors
  FileOpen $R3 "$PLUGINSDIR\left.txt" r
  IfErrors left_end
  left:
    FileRead $R3 $R0
    IfErrors left_close
    FileWrite $UninstallLog $R0
    Goto left
  left_close:
  FileClose $R3
  left_end:
  FileWrite $UninstallLog "${LOG_END}$\r$\n"
  !insertmacro CloseUninstallLog
  ClearErrors
FunctionEnd

;;;;;;;;;;;;;;;;;;;;
; 5. Installations ;
;;;;;;;;;;;;;;;;;;;;
!macro InstallFile FILEREGEX
  ClearErrors
  File "${FILEREGEX}"
  !insertmacro RequireUpdateWrite
!macroend

!macro InstallFolder FOLDER
  ClearErrors
  SetOutPath "$INSTDIR\${FOLDER}"
  File /r /x "*.pdb" /x "*.dll.a" "${FOLDER}\*.*"
  !insertmacro RequireUpdateWrite
  SetOutPath "$INSTDIR"
!macroend

!macro InstallFolderOptional FOLDER
  ClearErrors
  SetOutPath "$INSTDIR\${FOLDER}"
  File /nonfatal /r /x "*.pdb" /x "*.dll.a" "${FOLDER}\*.*"
  !insertmacro RequireUpdateWrite
  SetOutPath "$INSTDIR"
!macroend
;;; End of Macros
