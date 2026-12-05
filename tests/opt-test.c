#include "common.h"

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
/* Inject reader errors after opening real SQLite connections. Permanent
 * snapshot errors must not repeat a potentially expensive file copy. */
static unsigned reads;
static int read_failure(GArray *a, sqlite3 *db, sqlite3_int64 limit) {
 (void)a;(void)db;reads++;
 if(reads==1) return SQLITE_BUSY;
 if(limit==0) return SQLITE_ERROR;
 return reads==2 ? SQLITE_LOCKED : SQLITE_OK;
}
static void check_snapshot_retries(Data *d) {
 char *path=g_build_filename(d->profile,d->browser->kind==FIREFOX?"places.sqlite":"History",NULL);
 GArray *a=g_array_new(FALSE,FALSE,sizeof(Entry));char *error;
 reads=0;error=database_load(a,path,read_failure,0);assert(error && reads==2);g_free(error);
 reads=0;error=database_load(a,path,read_failure,1);assert(!error && reads==3);
 g_array_unref(a);g_free(path);
}
int main(int argc,char **argv) {
 assert(argc==3); Mode m=mode; Data *d; unsigned int expected=atoi(argv[2]);
 start(&m,"history");d=m.private_data;assert(!d->exec&&!d->ranked);assert(!d->lists[HISTORY].error);assert(webnav_count(&m)==expected);assert(!strcmp(get_entry(&m,0)->url,"https://new.test"));assert(!d->lists[BOOKMARKS].entries);check_snapshot_retries(d);webnav_destroy(&m);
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
