/* hello.c: speak a sentence through the ECI library and write raw samples. */
#include <stdio.h>
#include "eci.h"

static ECICallbackReturn on_message(ECIHand engine, ECIMessage message, long param, void *data)
{
    (void)engine;
    if (message == eciWaveformBuffer && param > 0) {
        /* the buffer given to eciSetOutputBuffer holds `param` 16-bit samples */
        fwrite(((short **)data)[0], sizeof(short), (size_t)param, stdout);
    }
    return eciDataProcessed;
}

int main(void)
{
    static short buffer[2048];
    short *bufp = buffer;
    ECIHand h = eciNew();
    if (h == NULL_ECI_HAND) { fputs("the engine cannot be created\n", stderr); return 1; }
    eciRegisterCallback(h, on_message, &bufp);
    eciSetOutputBuffer(h, 2048, buffer);
    eciAddText(h, "The cat sat on the mat.");
    eciSynthesize(h);
    eciSynchronize(h);
    eciDelete(h);
    return 0;
}
