!insertmacro LANGFILE_EXT English
${LangFileString} Name_Section01 "Terrikon (required)"
${LangFileString} Name_Section02a "Start menu shortcut"
${LangFileString} Name_Section02b "Desktop shortcut"
${LangFileString} Name_Section34 "Web plugins"
${LangFileString} Name_Section03 "Mozilla plugin"
${LangFileString} Name_Section04 "ActiveX plugin"
${LangFileString} Name_Section05 "Disc playback"
${LangFileString} Name_Section06 "File associations"
${LangFileString} Name_SectionGroupAudio "Audio files"
${LangFileString} Name_SectionGroupVideo "Video files"
${LangFileString} Name_SectionGroupOther "Other"
${LangFileString} Name_Section07 "Context menu"
${LangFileString} Name_Section08 "Reset settings and cache"
${LangFileString} Name_Section09 "FFmpeg (clips, waveforms)"
${LangFileString} Desc_Section09 "For clips, waveforms and seek bar thumbnails. Downloaded on first start."
${LangFileString} Name_Section10 "yt-dlp (web links)"
${LangFileString} Desc_Section10 "For links to video sites. Downloaded on first start."
${LangFileString} Name_Section11 "Check for new versions"
${LangFileString} Desc_Section11 "Look on GitHub at start. Each user can change this in the preferences."

${LangFileString} Desc_Section01 \
    "Program files"
${LangFileString} Desc_Section02a \
    "Add a shortcut to the Start menu"
${LangFileString} Desc_Section02b \
    "Add a shortcut to the desktop"
${LangFileString} Desc_Section04 \
    "ActiveX plugin"
${LangFileString} Desc_Section05 \
    "Open DVD, CD and Blu-ray discs with Terrikon"
${LangFileString} Desc_Section06 \
    "Open these file types with Terrikon"
${LangFileString} Desc_Section07 \
    "Add Play with Terrikon and Add to Terrikon playlist to the Explorer context menu"
${LangFileString} Desc_Section08 \
    "Delete settings and cache left by a previous installation"

${LangFileString} Name_Section91 "Terrikon"
${LangFileString} Name_Section92 "Settings and cache"

${LangFileString} Desc_Section91 \
"Remove Terrikon"
${LangFileString} Desc_Section92 \
"Also delete your settings and cache"

${LangFileString} Uninstall_KeepsData "Terrikon will be removed from the folder below. Your settings, media library and downloaded tools stay in %APPDATA%\terrikon and %LOCALAPPDATA%\terrikon."

${LangFileString} ShellAssociation_Play "Play"
${LangFileString} ContextMenuEntry_PlayWith "Play with Terrikon"
${LangFileString} ContextMenuEntry_AddToPlaylist "Add to Terrikon playlist"

${LangFileString} Finish_DefaultPlayer "Choose the default player in Windows settings"
${LangFileString} Link_VisitWebsite "Terrikon on GitHub"

${LangFileString} Name_InstTypeRecommended "Recommended"
${LangFileString} Name_InstTypeMinimum "Minimum"
${LangFileString} Name_InstTypeFull "Full"

${LangFileString} Action_OnArrivalDVD "Play DVD movie"
${LangFileString} Action_OnArrivalAudioCD "Play audio CD"
${LangFileString} Action_OnArrivalVCDMovie "Play VCD movie"
${LangFileString} Action_OnArrivalSVCDMovie "Play SVCD movie"
${LangFileString} Action_OnArrivalVideoFiles "Play video files"
${LangFileString} Action_OnArrivalMusicFiles "Play audio files"
${LangFileString} Action_OnArrivalDVDAudio "Play audio DVD"
${LangFileString} Action_OnArrivalBluray "Play Blu-ray"

${LangFileString} Language_Question "Language of the setup and of the player"
${LangFileString} Language_Auto "As in Windows"

${LangFileString} License_NextText "Click Next to continue."

${LangFileString} Detail_CheckProcesses "Checking running processes..."
${LangFileString} Detail_NoPluginCache "The plugin cache was not created. Terrikon will start more slowly."
${LangFileString} MessageBox_VLCRunning "Terrikon is running and will be closed."
${LangFileString} MessageBox_VLCUnableToClose "Could not close Terrikon. Close it and try again."
${LangFileString} MessageBox_InstallAborted "Installation aborted."

${LangFileString} Reinstall_Headline "Already installed"
${LangFileString} Reinstall_HeadlineInstall "Choose how to install Terrikon."
${LangFileString} Reinstall_HeadlineMaintenance "Choose what to do."
${LangFileString} Reinstall_MessageOlder "An older version of Terrikon is installed."
${LangFileString} Reinstall_MessageNewer "A newer version of Terrikon is installed."
${LangFileString} Reinstall_MessageSame "Terrikon ${VERSION} is already installed."
${LangFileString} Reinstall_OptionUpgrade "Update, keep the current settings"
${LangFileString} Reinstall_OptionDowngrade "Install this version, keep the current settings"
${LangFileString} Reinstall_OptionComponents "Add or remove components"
${LangFileString} Reinstall_OptionAdvanced "Choose components"
${LangFileString} Reinstall_OptionUninstall "Uninstall Terrikon"

${LangFileString} MessageBox_CloseBeforeSetup "Close any running Terrikon windows, then select Retry. Setup has not changed the program files."
${LangFileString} MessageBox_CloseBeforeUninstall "Close any running Terrikon windows, then select Retry. Nothing has been removed yet."
${LangFileString} MessageBox_FolderInUse "Another program is installed in this folder:$\n$INSTDIR$\n$\nChoose another folder. Terrikon would replace files of that program."
${LangFileString} MessageBox_FileInUse "Setup cannot replace this file:$\n$INSTDIR\$R0$\n$\nClose the programs that may be using it, then select Retry. Setup has not changed the program files."
${LangFileString} MessageBox_NotEnoughSpace "Setup needs $1 MB of free space in this folder:$\n$0$\n$\nFree some space, then select Retry. Setup has not changed the program files."
${LangFileString} MessageBox_InstallIncomplete "Terrikon was not installed completely and may not start. Check the free disk space, then download the installer and open it manually:$\n${PRODUCT_WEB_SITE}/releases"
${LangFileString} MessageBox_OpenManually "Terrikon is installed. Setup was run by another user, so it does not open the player. Open Terrikon yourself."
${LangFileString} MessageBox_UpdateTargetUnavailable "No older registered Terrikon installation was found. Download the installer and open it manually."

${LangFileString} MessageBox_Needs64Bit "Terrikon needs 64-bit Windows."
${LangFileString} MessageBox_NeedsARM64 "This installer is for Windows on ARM64. Download the win64 installer for this computer."
${LangFileString} MessageBox_NeedsWindows7 "Terrikon needs Windows 7 or newer."
${LangFileString} MessageBox_InstalledVersionUnknown "The installed Terrikon version could not be determined. Setup was stopped."
${LangFileString} MessageBox_NormalWindows "This installer requires Windows 10 or newer. Use the legacy installer for this version of Windows."
${LangFileString} MessageBox_UpdateVariantMismatch "The installed Terrikon package (normal or legacy) could not be identified. Automatic update was stopped. Choose a package for your Windows version and run its installer manually."
${LangFileString} MessageBox_UpdateVariantMismatchKnown "Installed Terrikon package: $0. This installer: ${PACKAGE_VARIANT}.$\n$\nDownload and open $1 to update."
${LangFileString} MessageBox_UpdateVariantMismatchOlderWindows "Installed Terrikon package: $0. This installer: ${PACKAGE_VARIANT}.$\n$\nThe matching file ($1) requires Windows 10 or later. To switch to legacy on this Windows version, open this legacy installer manually."
