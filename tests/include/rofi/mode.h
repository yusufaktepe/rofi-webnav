#ifndef TEST_MODE_H
#define TEST_MODE_H
#include <glib.h>
typedef void rofi_int_matcher; typedef int ModeMode; typedef struct Mode Mode;
struct Mode {int abi_version; const char *name; int type; void *private_data; int (*_init)(Mode*); void (*_destroy)(Mode*); unsigned int (*_get_num_entries)(const Mode*); int (*_token_match)(const Mode*,rofi_int_matcher**,unsigned int); char *(*_preprocess_input)(Mode*,const char*); char *(*_get_display_value)(const Mode*,unsigned int,int*,GList**,int); char *(*_get_completion)(const Mode*,unsigned int); char *(*_get_message)(const Mode*); ModeMode (*_result)(Mode*,int,char**,unsigned int);};
#define ABI_VERSION 1
#define MODE_TYPE_SWITCHER 1
#define MENU_CUSTOM_COMMAND 0x10000
#define MENU_LOWER_MASK 0xffff
#define MENU_NEXT 0x20000
#define MENU_PREVIOUS 0x40000
#define MENU_QUICK_SWITCH 0x80000
#define MENU_OK 0x100000
#define MENU_CANCEL 0x200000
#define MENU_CUSTOM_INPUT 0x400000
#define RELOAD_DIALOG 1002
#define RESET_DIALOG 1004
#define MODE_EXIT 1000
#define NEXT_DIALOG 1001
#define PREVIOUS_DIALOG 1003
#endif
