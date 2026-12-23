; Each export tail-jumps to the real function, so no signatures are needed.
; The index matches kExports in proxy.cpp.
EXTERN g_real:QWORD

.code

STUB MACRO name, index
name PROC
    jmp QWORD PTR [g_real + index * 8]
name ENDP
ENDM

STUB proxy_GetFileVersionInfoA, 0
STUB proxy_GetFileVersionInfoByHandle, 1
STUB proxy_GetFileVersionInfoExA, 2
STUB proxy_GetFileVersionInfoExW, 3
STUB proxy_GetFileVersionInfoSizeA, 4
STUB proxy_GetFileVersionInfoSizeExA, 5
STUB proxy_GetFileVersionInfoSizeExW, 6
STUB proxy_GetFileVersionInfoSizeW, 7
STUB proxy_GetFileVersionInfoW, 8
STUB proxy_VerFindFileA, 9
STUB proxy_VerFindFileW, 10
STUB proxy_VerInstallFileA, 11
STUB proxy_VerInstallFileW, 12
STUB proxy_VerLanguageNameA, 13
STUB proxy_VerLanguageNameW, 14
STUB proxy_VerQueryValueA, 15
STUB proxy_VerQueryValueW, 16

END
