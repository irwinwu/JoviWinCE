#include "careasy_address.h"
#include <string.h>

static int address_space(unsigned char value)
{
    return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

static char *address_number(char *target, unsigned value)
{
    if (value >= 100) *target++ = (char)('0' + value / 100);
    if (value >= 10) *target++ = (char)('0' + value / 10 % 10);
    *target++ = (char)('0' + value % 10);
    return target;
}

int cm_address_parse(const char *input, cm_address *output)
{
    const char *begin;
    const char *end;
    const char *position;
    unsigned octets[4];
    unsigned index;
    size_t length = 0;
    cm_address parsed;
    char *target;
    if (!input || !output) return 0;
    memset(output, 0, sizeof(*output));
    while (length < CM_ADDRESS_INPUT_CAPACITY && input[length]) ++length;
    if (!length || length == CM_ADDRESS_INPUT_CAPACITY) return 0;
    begin = input;
    end = input + length;
    while (begin < end && address_space((unsigned char)*begin)) ++begin;
    while (end > begin && address_space((unsigned char)end[-1])) --end;
    if (end - begin >= 7 &&
        (begin[0] == 'h' || begin[0] == 'H') &&
        (begin[1] == 't' || begin[1] == 'T') &&
        (begin[2] == 't' || begin[2] == 'T') &&
        (begin[3] == 'p' || begin[3] == 'P') &&
        begin[4] == ':' && begin[5] == '/' && begin[6] == '/') begin += 7;
    position = begin;
    for (index = 0; index < 4; ++index) {
        unsigned value = 0;
        unsigned digits = 0;
        while (position < end && *position >= '0' && *position <= '9') {
            if (++digits > 3) return 0;
            value = value * 10 + (unsigned)(*position++ - '0');
        }
        if (!digits || value > 255) return 0;
        octets[index] = value;
        if (index != 3 && (position == end || *position++ != '.')) return 0;
    }
    if (!octets[0] || octets[0] == 127 || octets[0] >= 224) return 0;
    if (position < end && *position == ':') {
        unsigned port = 0;
        unsigned digits = 0;
        ++position;
        while (position < end && *position >= '0' && *position <= '9') {
            if (++digits > 5) return 0;
            port = port * 10 + (unsigned)(*position++ - '0');
        }
        if (!digits || port != CAREASY_DEFAULT_PORT) return 0;
    }
    if (position < end && *position == '/') ++position;
    if (position != end) return 0;
    memset(&parsed, 0, sizeof(parsed));
    target = parsed.host;
    for (index = 0; index < 4; ++index) {
        if (index) *target++ = '.';
        target = address_number(target, octets[index]);
    }
    *target = 0;
    memcpy(parsed.text, parsed.host, (size_t)(target - parsed.host));
    memcpy(parsed.text + (target - parsed.host), ":5678", 6);
    parsed.port = CAREASY_DEFAULT_PORT;
    *output = parsed;
    return 1;
}
