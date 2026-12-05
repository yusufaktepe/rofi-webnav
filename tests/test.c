#include "common.h"

static void
check_hints(Mode *m)
{
 Data *d=m->private_data;
 char *msg=message(m);
 const char *line=strchr(msg,'\n'), *last;
 const char *labels[]={"<u>B</u>ookmarks","<u>F</u>olders","<u>N</u>icknames","<u>H</u>istory","<u>S</u>earch"};
 const View order[]={BOOKMARKS,FOLDERS,NICKNAMES,HISTORY,SEARCH};
 assert(g_str_has_prefix(msg,"<b>"));
 assert(line && !strchr(line+1,'\n'));
 assert(line-msg >= (int)strlen("</span>") && !strncmp(line-strlen("</span>"),"</span>",strlen("</span>")));
 assert(strstr(msg,"</b>  <span size=\"small\" alpha=\"70%\">("));
 assert(!strstr(msg,"line_height"));
 if(d->current==FOLDERS) {
  const char *path=d->folder==ROOT?"Bookmarks":strchr(g_array_index(d->lists[BOOKMARKS].entries,Entry,d->folder).text,'\n')+1;
  char *escaped=g_markup_escape_text(path,-1), *heading=g_strdup_printf("<b>%s</b>  ",escaped);
  assert(!strncmp(msg,heading,strlen(heading)));
  g_free(heading);g_free(escaped);
 }
 assert(!strstr(line,"Alt+") && !strstr(line,"Shift+"));
 assert(g_str_has_prefix(line+1,"<span alpha=\"50%\">‹</span>"));
 assert(g_str_has_suffix(line,"   <span alpha=\"50%\">›</span>"));
 last=line;
 for(unsigned i=0;i<G_N_ELEMENTS(order);i++) {
  const char *label=strstr(line,labels[i]);
  if(order[i]==NICKNAMES && !has_nicknames(d)) assert(!label);
  else {
   char *expected=g_strdup_printf(order[i]==d->current?"<b>%s</b>":"<span alpha=\"70%%\">%s</span>",labels[i]);
   assert(label && label>last && strstr(last,expected));
   assert(!strstr(label+strlen(labels[i]),labels[i]));
   last=label;
   g_free(expected);
  }
 }
 g_free(msg);
}

int main(int argc,char **argv) {
 assert(argc==2);Mode m=mode;Data *d;char *msg,*id,*before,*after;int ff=!strcmp(argv[1],"firefox"),vi=!strcmp(argv[1],"vivaldi"),nick=ff||vi;
 if(!strncmp(argv[1],"partial-",8)) {
  const char *expected = !strcmp(argv[1],"partial-local") ? "guid:a" : "account:guid:a";
  start(&m,"bookmarks");d=m.private_data;
  assert(webnav_count(&m)==1 && !strcmp(get_entry(&m,0)->id,expected));
  assert(d->lists[BOOKMARKS].error);
  assert(strstr(d->lists[BOOKMARKS].error,!strcmp(argv[1],"partial-local")?"Account:":"Local:"));
  action(&m,MENU_CUSTOM_COMMAND|1,0);assert(d->current==FOLDERS && webnav_count(&m)==1);
  action(&m,MENU_CUSTOM_COMMAND|1,0);assert(webnav_count(&m)==1 && !strcmp(get_entry(&m,0)->id,expected));
  webnav_destroy(&m);puts(argv[1]);return 0;
 }
 if(!strcmp(argv[1],"bad")) {start(&m,"folders");d=m.private_data;assert(d->profile_error && !webnav_count(&m));webnav_destroy(&m);return 0;}
 start(&m,"bookmarks");d=m.private_data;assert(has_nicknames(d)==nick);assert(!d->ranked && !d->exec);g_free(preprocess_input(&m,"not-an-exact-nickname"));assert(!d->ranked);expect(&m,BOOKMARKS,ff?4:vi?2:3);
 if(ff) {assert(!strcmp(get_entry(&m,0)->id,"guid:a"));assert(!strcmp(get_entry(&m,1)->id,"guid:b"));assert(!strcmp(get_entry(&m,2)->id,"guid:template"));assert(!strcmp(get_entry(&m,3)->id,"guid:c"));}
 if(!ff&&!vi) {assert(!strcmp(get_entry(&m,2)->id,"account:guid:a"));}
 check_hints(&m);
 d->error=g_strdup("<error & details>");msg=message(&m);assert(strstr(msg,"\n&lt;error &amp; details&gt;"));g_free(msg);g_clear_pointer(&d->error,g_free);
 if(nick) {
  active.input=ff?"cc":"aa";g_free(preprocess_input(&m,active.input));assert(d->priority==1);
  Entry *original=g_ptr_array_index(d->visible,0);active.input="";
  int style=0;char *label=print_entry(&m,0,&style,NULL,1);g_free(label);
  assert(!d->priority && get_entry(&m,0)==original);
  assert(d->nicknamed && d->nicknamed->len==(ff?2:1));
 } else assert(!d->nicknamed);
 assert(!d->folder_restored);
 if(nick) {assert(action(&m,MENU_CUSTOM_COMMAND | 5,1)==RESET_DIALOG);assert(d->current==SEARCH);action(&m,MENU_CUSTOM_COMMAND | 5,0);expect(&m,HISTORY,2);action(&m,MENU_CUSTOM_COMMAND | 5,0);expect(&m,NICKNAMES,ff?2:1);active.input=ff?"cc":"aa";g_free(preprocess_input(&m,active.input));assert(d->priority==1 && !strcmp(get_entry(&m,0)->id,ff?"guid:c":"guid:a"));action(&m,MENU_CUSTOM_COMMAND | 6,0);assert(d->current==HISTORY);action(&m,MENU_CUSTOM_COMMAND | 6,0);assert(d->current==SEARCH);action(&m,MENU_CUSTOM_COMMAND | 6,0);expect(&m,BOOKMARKS,ff?4:2);} else {action(&m,MENU_CUSTOM_COMMAND | 5,1);assert(d->current==SEARCH);action(&m,MENU_CUSTOM_COMMAND | 6,0);expect(&m,BOOKMARKS,3);}
 assert(action(&m,MENU_CUSTOM_COMMAND | 6,1)==RESET_DIALOG);expect(&m,FOLDERS,ff?2:vi?2:3);check_hints(&m);assert(d->folder_restored);assert(!get_entry(&m,0)->url);
 action(&m,MENU_OK,0);expect(&m,FOLDERS,ff?3:2);check_hints(&m);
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
  /* A pending nickname selection must not target another Rofi mode. */
  active.selected=1;active.input="cc";g_free(preprocess_input(&m,active.input));
  active.sw=NULL;idle();assert(active.selected==1);active.sw=&m;
  active.input="aa";g_free(preprocess_input(&m,active.input));idle();assert(active.selected==0);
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
  action(&m,MENU_CUSTOM_COMMAND | 6,active.selected);assert(d->current==order[i]);check_hints(&m);
 }
 assert(action(&m,MENU_CUSTOM_COMMAND | 6,0)==RESET_DIALOG && d->current==BOOKMARKS);
 for(int i=4;i>=0;i--) {
  if(order[i]==NICKNAMES && !nick) continue;
  action(&m,MENU_CUSTOM_COMMAND | 5,active.selected);assert(d->current==order[i]);check_hints(&m);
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
 assert(action(&m,MENU_CUSTOM_COMMAND|4,0)==RESET_DIALOG && d->current==BOOKMARKS && d->search && !search_count(d->search));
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
 assert(action(&m,MENU_CUSTOM_COMMAND|7,0)==RESET_DIALOG && d->current==BOOKMARKS && d->search && !search_count(d->search));
 webnav_destroy(&m);idle();
 puts(argv[1]);return 0;
}
