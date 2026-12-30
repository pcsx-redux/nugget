// One byte of initialized data, so that .data does not end on a word.
char g_flag = 1;
char g_buffer[16];

__attribute__((section(".start"))) void _start() {
    char* p = g_buffer;
    asm volatile("" : "+r"(p));
    *p = g_flag;
    asm volatile("" : : : "memory");
}
