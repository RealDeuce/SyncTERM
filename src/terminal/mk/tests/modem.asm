; SPDX-License-Identifier: BSD-2-Clause
; Enable COM1 auto-answer at 19200 baud, then wait for carrier.
bits 16
org 100h
mov dx,3fbh
mov al,83h
out dx,al
mov dx,3f8h
mov al,6
out dx,al
inc dx
xor al,al
out dx,al
mov dx,3fbh
mov al,3
out dx,al
inc dx
mov al,0bh
out dx,al
mov si,cmd
send:
lodsb
test al,al
jz waitcon
push ax
ready:
mov dx,3fdh
in al,dx
test al,20h
jz ready
pop ax
mov dx,3f8h
out dx,al
jmp send
waitcon:
mov dx,3feh
in al,dx
test al,80h
jz waitcon
ret
cmd db 'ATS0=1',13,0
