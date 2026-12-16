#include "compiler.h"
#include "anya.h"

EXPORT const char *anya_strerror(anya_error_t error) {
    switch (error) {
        case ANYA_E_SUCCESS:
            return "success";
        case ANYA_E_OUT_OF_MEMORY:
            return "out of memory";
        case ANYA_E_NO_DEVICE:
            return "no device";
        case ANYA_E_NOT_ANYA_DEVICE:
            return "not Anya device";
        case ANYA_E_USB_ERROR:
            return "USB error";
        case ANYA_E_TIMEOUT:
            return "USB timeout";
        case ANYA_E_HANDLER_ERROR:
            return "invalid response from handler";
        case ANYA_E_JTAG_ERROR:
            return "JTAG error";
        case ANYA_E_UNKNOWN_ERROR:
            return "unknown error";
        default:
            return "undefined error";
    }
}
