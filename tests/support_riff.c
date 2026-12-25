#include "../src/support/riff.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    uint8_t short_header[] = {
        'R','I','F','F', 5,0,0,0, 'W','A','V','E', 'f'
    };
    uint8_t short_padding[] = {
        'R','I','F','F', 13,0,0,0, 'W','A','V','E',
        'd','a','t','a', 1,0,0,0, 0
    };
    uint8_t valid[] = {
        'R','I','F','F', 14,0,0,0, 'W','A','V','E',
        'd','a','t','a', 1,0,0,0, 110,0
    };
    assert(!riff_parse(FOURCC("WAVE"), short_header, sizeof(short_header)));
    assert(!riff_parse(FOURCC("WAVE"), short_padding, sizeof(short_padding)));
    riff_chunk_t *riff = riff_parse(FOURCC("WAVE"), valid, sizeof(valid));
    assert(riff);
    riff_chunk_t *data = riff_find_chunk(riff, FOURCC("data"), 0u);
    assert(data && data->datasz == 1 && data->data[0] == 110);
    riff_free_chunk(riff);
    puts("RIFF bounds passed");
    return 0;
}
