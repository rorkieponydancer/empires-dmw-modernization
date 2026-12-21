	.text
	.globl _getdevice_hook
_getdevice_hook:
	cmpl $0, _g_log_getdevice
	je 1f
	pushal
	pushl 32(%esp)
	call _log_getdevice_caller
	addl $4, %esp
	popal
1:
	jmp *_getdevice_trampoline
