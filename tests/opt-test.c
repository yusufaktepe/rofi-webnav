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
static void start(Mode *m,const char *v) {assert(!setenv("ROFI_WEBNAV_MODE",v,1));active.sw=m;active.input="";active.selected=42;assert(webnav_init(m));assert(view.available);idle();}
static unsigned writes;
gboolean __real_g_file_set_contents_full(const char*,const char*,gssize,GFileSetContentsFlags,int,GError**);
gboolean __wrap_g_file_set_contents_full(const char *p,const char *s,gssize len,GFileSetContentsFlags f,int m,GError **err) {writes++;return __real_g_file_set_contents_full(p,s,len,f,m,err);}
static void compare_view(Data *d) {
 GArray *a=d->lists[BOOKMARKS].entries;unsigned j=0;
 bookmark_view(d);
 if(d->current==FOLDERS && d->folder!=ROOT) assert(g_ptr_array_index(d->visible,j++)==&up);
 for(unsigned pass=0;pass<2;pass++) for(unsigned i=0;i<a->len;i++) {
  Entry *e=&g_array_index(a,Entry,i);
  if((e->url!=NULL)==(pass!=0) && (d->current==FOLDERS?e->parent==d->folder:e->url!=NULL) && (d->current!=NICKNAMES||e->nickname)) assert(g_ptr_array_index(d->visible,j++)==e);
 }
 assert(d->visible->len==j);
}
int main(int argc,char **argv) {
 assert(argc==3); Mode m=mode; Data *d; unsigned int expected=atoi(argv[2]);
 start(&m,"history");d=m.private_data;assert(!d->exec&&!d->ranked);assert(!d->lists[HISTORY].error);assert(webnav_count(&m)==expected);assert(!strcmp(get_entry(&m,0)->url,"https://new.test"));assert(!d->lists[BOOKMARKS].entries);webnav_destroy(&m);
 start(&m,"bookmarks");d=m.private_data;assert(!d->lists[BOOKMARKS].error);assert(!d->ranked&&!d->exec);g_free(preprocess_input(&m,"not a nickname"));assert(!d->ranked);compare_view(d);d->current=NICKNAMES;compare_view(d);d->current=FOLDERS;d->folder=ROOT;compare_view(d);
 GArray *a=d->lists[BOOKMARKS].entries;
 for(unsigned i=0;i<a->len;i++){Entry *e=&g_array_index(a,Entry,i);if(!e->url){assert(e->end>i && e->end<=a->len);d->folder=i;compare_view(d);}}
 d->folder=ROOT;compare_view(d);unsigned old=writes;
 assert(action(&m,MENU_OK,0)==RESET_DIALOG);assert(writes==old+1);assert(d->folder!=ROOT);char *id=state_get(d,"folder","current");assert(!strcmp(id,folder_id(d)));g_free(id);
 old=writes;assert(action(&m,MENU_OK,0)==RESET_DIALOG);assert(writes==old+1);assert(d->folder==ROOT);id=state_get(d,"folder","current");assert(!strcmp(id,"root"));g_free(id);
 if(d->remember_row){id=state_get(d,"selection","root");assert(id && !strcmp(id,get_entry(&m,0)->id));g_free(id);}else assert(!state_get(d,"selection","root"));
 assert(!d->exec);webnav_destroy(&m);
 puts(argv[1]);return 0;
}
