/* rtbench host load: one plain busy-loop process (ADR-0001's uncooperative
 * load model — no stress-ng dependency). k copies contend with the enclave
 * host processes under untrusted Linux on the single measurement hart. */
int main(void)
{
  volatile unsigned long x = 0;
  for (;;)
    x++;
  return 0;
}
