#include <fileclipboard/fileclipboard.h>

int main()
{
    fileclipboard_result_free(nullptr);
    return fileclipboard_result_count(nullptr) == 0 &&
           fileclipboard_result_path(nullptr, 0) == nullptr ? 0 : 1;
}
