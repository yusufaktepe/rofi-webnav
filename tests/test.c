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
static void expect(Mode *m,int viewnum,unsigned count) { Data *d=m->private_data;assert(d->current==(unsigned)viewnum);if(d->lists[d->current==HISTORY?HISTORY:BOOKMARKS].error)fprintf(stderr,"%s\n",d->lists[d->current==HISTORY?HISTORY:BOOKMARKS].error);assert(!d->lists[d->current==HISTORY?HISTORY:BOOKMARKS].error);assert(webnav_count(m)==count);
 if (!has_nicknames(d)) {
  assert(!d->ranked && !d->priority);
  Entry *first=count?get_entry(m,0):NULL;
  char *query=preprocess_input(m,"AA");
  assert(!strcmp(query,"AA") && !d->ranked && !d->priority);
  g_free(query);
  if(count) assert(get_entry(m,0)==first);
 }
 else if (viewnum!=HISTORY && count) assert(!d->priority);
 }
static void start(Mode *m,const char *v) {assert(!setenv("ROFI_WEBNAV_MODE",v,1));active.sw=m;active.input="";active.selected=42;assert(webnav_init(m));assert(view.available);idle();}
int main(int argc,char **argv) {
 assert(argc==2);Mode m=mode;Data *d;char *msg,*id,*before,*after;int ff=!strcmp(argv[1],"firefox"),vi=!strcmp(argv[1],"vivaldi"),nick=ff||vi;
 if(!strcmp(argv[1],"bad")) {start(&m,"folders");d=m.private_data;assert(d->profile_error && !webnav_count(&m));webnav_destroy(&m);return 0;}
 start(&m,"bookmarks");d=m.private_data;assert(has_nicknames(d)==nick);assert(!d->ranked && !d->exec);g_free(preprocess_input(&m,"not-an-exact-nickname"));assert(!d->ranked);expect(&m,BOOKMARKS,ff?4:vi?2:3);
 if(ff) {assert(!strcmp(get_entry(&m,0)->id,"guid:a"));assert(!strcmp(get_entry(&m,1)->id,"guid:b"));assert(!strcmp(get_entry(&m,2)->id,"guid:template"));assert(!strcmp(get_entry(&m,3)->id,"guid:c"));}
 if(!ff&&!vi) {assert(!strcmp(get_entry(&m,2)->id,"account:guid:a"));}
 msg=message(&m);assert((strstr(msg,"Alt+n")!=NULL)==nick);g_free(msg);
 if(nick) {
  active.input=ff?"cc":"aa";g_free(preprocess_input(&m,active.input));assert(d->priority==1);
  Entry *original=g_ptr_array_index(d->visible,0);active.input="";
  int style=0;char *label=print_entry(&m,0,&style,NULL,1);g_free(label);
  assert(!d->priority && get_entry(&m,0)==original);
  assert(d->nicknamed && d->nicknamed->len==(ff?2:1));
 } else assert(!d->nicknamed);
 assert(!d->folder_restored);
 if(nick) {action(&m,MENU_CUSTOM_COMMAND|2,1);expect(&m,NICKNAMES,ff?2:1);active.input=ff?"cc":"aa";g_free(preprocess_input(&m,active.input));assert(d->priority==1 && !strcmp(get_entry(&m,0)->id,ff?"guid:c":"guid:a"));action(&m,MENU_CUSTOM_COMMAND|2,0);expect(&m,BOOKMARKS,ff?4:2);} else {action(&m,MENU_CUSTOM_COMMAND|2,1);expect(&m,BOOKMARKS,3);}
 action(&m,MENU_CUSTOM_COMMAND|1,1);expect(&m,FOLDERS,ff?2:vi?2:3);assert(d->folder_restored);assert(!get_entry(&m,0)->url);
 action(&m,MENU_OK,0);expect(&m,FOLDERS,ff?3:2);
 if(ff) {action(&m,MENU_OK,1);expect(&m,FOLDERS,3);assert(!strcmp(get_entry(&m,1)->id,"guid:b"));}
 unsigned folder=d->folder;char *fid=g_strdup(folder_id(d));selection_save(d,get_entry(&m,1));id=state_get(d,"folder","current");assert(!strcmp(id,fid));g_free(id);
 action(&m,MENU_CUSTOM_COMMAND,1);expect(&m,HISTORY,2);assert(active.selected==G_MAXUINT);assert(!strcmp(get_entry(&m,0)->url,"https://new.test"));
 assert(g_file_get_contents(d->statefile,&before,NULL,NULL));action(&m,MENU_CUSTOM_COMMAND|3,1);assert(g_file_get_contents(d->statefile,&after,NULL,NULL));assert(!strcmp(before,after));g_free(before);g_free(after);
 webnav_destroy(&m);start(&m,"folders");d=m.private_data;assert(d->folder==folder);assert(active.selected==1);g_free(fid);
 webnav_destroy(&m);start(&m,"nicknames");d=m.private_data;assert(d->current==(unsigned)(nick?NICKNAMES:BOOKMARKS));
 if(ff) {
  /* A saved nonzero row must not win over an exact nickname. */
  selection_save(d,get_entry(&m,1));webnav_destroy(&m);start(&m,"nicknames");d=m.private_data;
  assert(active.selected==1);
  active.input="AA";g_free(preprocess_input(&m,active.input));
  assert(active.selected==1 && d->priority==1);idle();
  assert(active.selected==0 && !strcmp(get_entry(&m,0)->id,"guid:a"));
  /* Manual navigation after the one-shot callback remains possible. */
  active.selected=1;idle();assert(active.selected==1);
  active.input="cc";g_free(preprocess_input(&m,active.input));idle();
  assert(active.selected==0 && !strcmp(get_entry(&m,0)->id,"guid:c"));
  /* Ignore stale requests when input is replaced or cleared before idle. */
  active.selected=1;active.input="aa";g_free(preprocess_input(&m,active.input));
  active.input="cc";idle();assert(active.selected==1);
  active.input="aa";g_free(preprocess_input(&m,active.input));
  active.input="a";g_free(preprocess_input(&m,active.input));idle();assert(active.selected==1);
  active.input="aa";g_free(preprocess_input(&m,active.input));active.input="";idle();
  assert(active.selected==1);ranking_sync(&m);assert(!d->priority);
  /* Exact matches take priority in the flat Bookmarks view too. */
  action(&m,MENU_CUSTOM_COMMAND|2,1);active.selected=2;
  active.input="cc";g_free(preprocess_input(&m,active.input));idle();
  assert(active.selected==0 && !strcmp(get_entry(&m,0)->id,"guid:c"));
  /* Pending selection is cancelled when the mode closes. */
  active.input="aa";g_free(preprocess_input(&m,active.input));assert(d->restore_source);
 }
 webnav_destroy(&m);idle();
 puts(argv[1]);return 0;
}
