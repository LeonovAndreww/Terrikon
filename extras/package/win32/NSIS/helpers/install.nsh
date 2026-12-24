; Never report a successful silent update after a failed payload write.
!macro RequireUpdateWrite
  ${If} $PerformUpdate == 1
  ${AndIf} ${Errors}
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

; Read the log up to the next file that a Terrikon setup installed.
; $R0: its name, empty at the end. $R2: 1 between LOG_BEGIN and LOG_END.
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
      StrCpy $R2 0
      Goto next
    StrCmp $R2 1 found
    ReadINIStr $R1 "$PLUGINSDIR\files.ini" "files" "$R0"
    StrCmp $R1 1 found
    ReadINIStr $R1 "$PLUGINSDIR\files.ini" "earlier" "$R0"
    StrCmp $R1 1 found next
  end:
    StrCpy $R0 ""
  found:
    ClearErrors
FunctionEnd

; Only the registered installation: the folder chosen for a first installation
; may hold the uninstall.log of another program.
Function OpenOldLog
  StrCpy $R2 0
  SetErrors
  ${If} $PreviousVersion != ""
  ${AndIf} $PreviousInstallDir == $INSTDIR
    ClearErrors
    FileOpen $UninstallLog "$INSTDIR\uninstall.log" r
  ${EndIf}
FunctionEnd

Function RemoveOldFiles
  Call OpenOldLog
  IfErrors done
  FileOpen $R3 "$PLUGINSDIR\left.txt" w
  loop:
    Call NextInstalledFile
    StrCmp $R0 "" end
    Delete "$INSTDIR\$R0"
    IfFileExists "$INSTDIR\$R0" 0 loop
    FileWrite $R3 "$R0$\r$\n" ; still in use, the next setup tries again
    Goto loop
  end:
  FileClose $R3
  FileClose $UninstallLog
  Delete "$INSTDIR\uninstall.log"
  Push "\"
  Call RemoveEmptyDirs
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
