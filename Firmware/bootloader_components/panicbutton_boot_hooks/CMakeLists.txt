# PanicButton bootloader hooks - latch POWER_EN as early as possible after power-on
# The bootloader hooks are weak symbols - the bootloader build links this
# component in because it defines bootloader_hooks_include()
idf_component_register(SRCS "panicbutton_boot_hooks.c")
