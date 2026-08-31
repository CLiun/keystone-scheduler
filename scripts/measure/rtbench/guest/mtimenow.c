/* Print the current mtime (rdtime) once. The launcher uses it to place the
 * common release epoch a fixed margin into the future. */
#include <stdio.h>

int main(void)
{
  unsigned long t;
  __asm__ volatile("rdtime %0" : "=r"(t));
  printf("%lu\n", t);
  return 0;
}
