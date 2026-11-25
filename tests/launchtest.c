#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include "../webnav.c"
struct RofiViewState {Mode *sw; unsigned int selected; const char *input;};
static RofiViewState active;
RofiViewState *rofi_view_get_active(void) {return &active;}
Mode *rofi_view_get_mode(RofiViewState *s) {return s->sw;}
const char *rofi_view_get_user_input(const RofiViewState *s) {return s->input;}
void rofi_view_set_selected_line(RofiViewState *s,unsigned int i) {s->selected=i;}
void rofi_view_queue_redraw(void) {}
int helper_token_match(rofi_int_matcher **t,const char *s) {(void)t;(void)s;return 0;}
static void idle(void) {while(g_main_context_iteration(NULL,FALSE));}
static ModeMode action(Mode *m,int key,unsigned row) {ModeMode r=webnav_result(m,key,NULL,row);active.selected=42;active.input="";idle();return r;}
static void expect(Mode *m,int viewnum,unsigned count) { Data *d=m->private_data;assert(d->current==(unsigned)viewnum);if(d->lists[d->current==HISTORY?HISTORY:BOOKMARKS].error)fprintf(stderr,"%s\n",d->lists[d->current==HISTORY?HISTORY:BOOKMARKS].error);assert(!d->lists[d->current==HISTORY?HISTORY:BOOKMARKS].error);assert(webnav_count(m)==count); }
static void start(Mode *m,const char *v) {assert(!setenv("ROFI_WEBNAV_MODE",v,1));active.sw=m;active.input="";active.selected=42;assert(webnav_init(m));assert(view.available);idle();}
int main(int argc,char **argv) {
 assert(argc==2); Mode m=mode; Data *d; char *a,*b; (void)action; (void)expect;
 start(&m,"bookmarks");d=m.private_data;
 assert(!d->exec);assert(d->remember_row == (strcmp(argv[1],"off")!=0));
 if(d->remember_row) {selection_save(d,get_entry(&m,0));assert(g_file_get_contents(d->statefile,&a,NULL,NULL));}
 else {assert(active.selected==G_MAXUINT);selection_save(d,get_entry(&m,0));}
 assert(!open_url(d,"javascript:alert(1)"));assert(!d->exec);
 assert(!open_url(d,"data:text/html,test"));assert(!open_url(d,"custom:payload"));
 assert(!safe_url("https://example.test/\n"));assert(safe_url("HTTPS://example.test/"));assert(safe_url("file:///tmp/test.html"));
 g_clear_pointer(&d->error,g_free);
 assert(open_url(d,"https://example.test/"));
 for(int i=0;i<100 && !g_file_test(g_getenv("TEST_ARGS"),G_FILE_TEST_EXISTS);i++)g_usleep(10000);
 assert(g_file_get_contents(g_getenv("TEST_ARGS"),&b,NULL,NULL)); puts(b);g_free(b);
 if(d->remember_row)g_free(a);
 webnav_destroy(&m); return 0;
}
