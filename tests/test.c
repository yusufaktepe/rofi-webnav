#include "common.h"

int main(int argc,char **argv) {
 assert(argc==2);Mode m=mode;Data *d;char *msg,*id,*before,*after;int ff=!strcmp(argv[1],"firefox"),vi=!strcmp(argv[1],"vivaldi"),nick=ff||vi;
 if(!strcmp(argv[1],"bad")) {start(&m,"folders");d=m.private_data;assert(d->profile_error && !webnav_count(&m));webnav_destroy(&m);return 0;}
 start(&m,"bookmarks");d=m.private_data;assert(has_nicknames(d)==nick);assert(!d->ranked && !d->exec);g_free(preprocess_input(&m,"not-an-exact-nickname"));assert(!d->ranked);expect(&m,BOOKMARKS,ff?4:vi?2:3);
 if(ff) {assert(!strcmp(get_entry(&m,0)->id,"guid:a"));assert(!strcmp(get_entry(&m,1)->id,"guid:b"));assert(!strcmp(get_entry(&m,2)->id,"guid:template"));assert(!strcmp(get_entry(&m,3)->id,"guid:c"));}
 if(!ff&&!vi) {assert(!strcmp(get_entry(&m,2)->id,"account:guid:a"));}
 msg=message(&m);assert(strstr(msg,"Shift+Left: Search") && strstr(msg,"Shift+Right: Folders"));g_free(msg);
 if(nick) {
  active.input=ff?"cc":"aa";g_free(preprocess_input(&m,active.input));assert(d->priority==1);
  Entry *original=g_ptr_array_index(d->visible,0);active.input="";
  int style=0;char *label=print_entry(&m,0,&style,NULL,1);g_free(label);
  assert(!d->priority && get_entry(&m,0)==original);
  assert(d->nicknamed && d->nicknamed->len==(ff?2:1));
 } else assert(!d->nicknamed);
 assert(!d->folder_restored);
 if(nick) {assert(action(&m,MENU_CUSTOM_COMMAND | 5,1)==RESET_DIALOG);assert(d->current==SEARCH);action(&m,MENU_CUSTOM_COMMAND | 5,0);expect(&m,HISTORY,2);action(&m,MENU_CUSTOM_COMMAND | 5,0);expect(&m,NICKNAMES,ff?2:1);active.input=ff?"cc":"aa";g_free(preprocess_input(&m,active.input));assert(d->priority==1 && !strcmp(get_entry(&m,0)->id,ff?"guid:c":"guid:a"));action(&m,MENU_CUSTOM_COMMAND | 6,0);assert(d->current==HISTORY);action(&m,MENU_CUSTOM_COMMAND | 6,0);assert(d->current==SEARCH);action(&m,MENU_CUSTOM_COMMAND | 6,0);expect(&m,BOOKMARKS,ff?4:2);} else {action(&m,MENU_CUSTOM_COMMAND | 5,1);assert(d->current==SEARCH);action(&m,MENU_CUSTOM_COMMAND | 6,0);expect(&m,BOOKMARKS,3);}
 assert(action(&m,MENU_CUSTOM_COMMAND | 6,1)==RESET_DIALOG);expect(&m,FOLDERS,ff?2:vi?2:3);assert(d->folder_restored);assert(!get_entry(&m,0)->url);
 action(&m,MENU_OK,0);expect(&m,FOLDERS,ff?3:2);
 if(ff) {action(&m,MENU_OK,1);expect(&m,FOLDERS,3);assert(!strcmp(get_entry(&m,1)->id,"guid:b"));}
 unsigned folder=d->folder;char *fid=g_strdup(folder_id(d));selection_save(d,get_entry(&m,1));id=state_get(d,"folder","current");assert(!strcmp(id,fid));g_free(id);
 action(&m,MENU_CUSTOM_COMMAND,1);expect(&m,HISTORY,2);assert(active.selected==G_MAXUINT);assert(!strcmp(get_entry(&m,0)->url,"https://new.test"));
 assert(g_file_get_contents(d->statefile,&before,NULL,NULL));action(&m,MENU_CUSTOM_COMMAND|3,1);assert(g_file_get_contents(d->statefile,&after,NULL,NULL));assert(!strcmp(before,after));g_free(before);g_free(after);
 webnav_destroy(&m);start(&m,"folders");d=m.private_data;assert(d->folder==folder);assert(active.selected==1);g_free(fid);
 webnav_destroy(&m);start(&m,"nicknames");d=m.private_data;assert(d->current==(nick?NICKNAMES:BOOKMARKS));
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
  action(&m,MENU_CUSTOM_COMMAND | 6,1);assert(d->current==HISTORY);action(&m,MENU_CUSTOM_COMMAND | 6,0);assert(d->current==SEARCH);action(&m,MENU_CUSTOM_COMMAND | 6,0);assert(d->current==BOOKMARKS);active.selected=2;
  active.input="cc";g_free(preprocess_input(&m,active.input));idle();
  assert(active.selected==0 && !strcmp(get_entry(&m,0)->id,"guid:c"));
  /* Pending selection is cancelled when the mode closes. */
  active.input="aa";g_free(preprocess_input(&m,active.input));assert(d->restore_source);
 }
 webnav_destroy(&m);idle();
 /* Full forward/backward cycles, including skipped Nicknames and wraparound. */
 start(&m,"bookmarks");d=m.private_data;
 View order[]={BOOKMARKS,FOLDERS,NICKNAMES,HISTORY,SEARCH};
 for(unsigned i=1;i<5;i++) {
  if(order[i]==NICKNAMES && !nick) continue;
  action(&m,MENU_CUSTOM_COMMAND | 6,active.selected);assert(d->current==order[i]);
 }
 assert(action(&m,MENU_CUSTOM_COMMAND | 6,0)==RESET_DIALOG && d->current==BOOKMARKS);
 for(int i=4;i>=0;i--) {
  if(order[i]==NICKNAMES && !nick) continue;
  action(&m,MENU_CUSTOM_COMMAND | 5,active.selected);assert(d->current==order[i]);
 }
 /* Original Alt shortcuts remain available alongside cycling. */
 assert(action(&m,MENU_CUSTOM_COMMAND,0)==RELOAD_DIALOG && d->current==HISTORY);
 assert(action(&m,MENU_CUSTOM_COMMAND,0)==RELOAD_DIALOG && d->current==BOOKMARKS);
 assert(action(&m,MENU_CUSTOM_COMMAND|1,0)==RESET_DIALOG && d->current==FOLDERS);
 assert(action(&m,MENU_CUSTOM_COMMAND|1,0)==RESET_DIALOG && d->current==BOOKMARKS);
 if(nick) {
  assert(action(&m,MENU_CUSTOM_COMMAND|2,0)==RESET_DIALOG && d->current==NICKNAMES);
  assert(action(&m,MENU_CUSTOM_COMMAND|2,0)==RESET_DIALOG && d->current==BOOKMARKS);
 } else assert(action(&m,MENU_CUSTOM_COMMAND|2,0)==RELOAD_DIALOG && d->current==BOOKMARKS);
 assert(action(&m,MENU_CUSTOM_COMMAND|4,0)==RESET_DIALOG && d->current==SEARCH);
 assert(action(&m,MENU_CUSTOM_COMMAND|4,0)==RESET_DIALOG && d->current==BOOKMARKS && !d->search);
 /* Alt+b toggles Bookmarks/Folders, or opens Bookmarks from other views. */
 assert(action(&m,MENU_CUSTOM_COMMAND|7,0)==RESET_DIALOG && d->current==FOLDERS);
 assert(action(&m,MENU_CUSTOM_COMMAND|7,0)==RESET_DIALOG && d->current==BOOKMARKS);
 action(&m,MENU_CUSTOM_COMMAND|1,0);assert(d->current==FOLDERS);
 assert(action(&m,MENU_CUSTOM_COMMAND|7,0)==RESET_DIALOG && d->current==BOOKMARKS);
 assert(action(&m,MENU_CUSTOM_COMMAND|7,0)==RESET_DIALOG && d->current==FOLDERS);
 assert(action(&m,MENU_CUSTOM_COMMAND|1,0)==RESET_DIALOG && d->current==BOOKMARKS);
 if(nick) {
  action(&m,MENU_CUSTOM_COMMAND|2,0);assert(d->current==NICKNAMES);
  assert(action(&m,MENU_CUSTOM_COMMAND|7,0)==RESET_DIALOG && d->current==BOOKMARKS);
 }
 action(&m,MENU_CUSTOM_COMMAND,0);assert(d->current==HISTORY);
 assert(action(&m,MENU_CUSTOM_COMMAND|7,0)==RELOAD_DIALOG && d->current==BOOKMARKS);
 action(&m,MENU_CUSTOM_COMMAND|4,0);assert(d->current==SEARCH);
 assert(action(&m,MENU_CUSTOM_COMMAND|7,0)==RESET_DIALOG && d->current==BOOKMARKS && !d->search);
 webnav_destroy(&m);idle();
 puts(argv[1]);return 0;
}
