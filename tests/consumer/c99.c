#include <fileclipboard/fileclipboard.h>

int main(void)
{
    fileclipboard_destroy(NULL);
    return fileclipboard_create(NULL) == FILECLIPBOARD_INVALID_ARGUMENT &&
           fileclipboard_probe(NULL) == FILECLIPBOARD_PRESENCE_UNKNOWN ? 0 : 1;
}
