
#if defined(ESP8266) || defined (ESP32)
// Have plenty of RAM, expand...
#define GLOBAL_CHAR_BUFFER_SIZE 512
#else
#define GLOBAL_CHAR_BUFFER_SIZE 128
#endif

#ifndef ESP32
#include "Logger.h"
char GlobalCharBuffer[GLOBAL_CHAR_BUFFER_SIZE+1];
#else
extern char GlobalCharBuffer[GLOBAL_CHAR_BUFFER_SIZE+1];
#endif



