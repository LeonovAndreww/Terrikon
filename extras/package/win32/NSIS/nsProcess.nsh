!define nsProcess::FindProcess `!insertmacro nsProcess::FindProcess`

!macro nsProcess::FindProcess _FILE _ERR
	nsProcess::_FindProcess /NOUNLOAD `${_FILE}`
	Pop ${_ERR}
!macroend


; 1 if the desktop belongs to the user running the setup
!define nsProcess::ShellIsOurs `!insertmacro nsProcess::ShellIsOurs`

!macro nsProcess::ShellIsOurs _RESULT
	nsProcess::_ShellIsOurs /NOUNLOAD
	Pop ${_RESULT}
!macroend


!define nsProcess::CloseProcess `!insertmacro nsProcess::CloseProcess`

!macro nsProcess::CloseProcess _FILE _ERR
	nsProcess::_CloseProcess /NOUNLOAD `${_FILE}`
	Pop ${_ERR}
!macroend
