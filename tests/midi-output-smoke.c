#include <unistd.h>
#include "sparc_midi.h"

int main(void)
{
    sm_midi_t *midi = sm_midi_open("/dev/midi0");
    if (!midi) return 1;
    int started = sm_midi_note_on(midi, 0, 60, 76);
    sleep(1);
    int stopped = sm_midi_note_off(midi, 0, 60, 0);
    sm_midi_close(midi);
    return started < 0 || stopped < 0;
}
