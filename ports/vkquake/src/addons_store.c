/* SPDX-License-Identifier: GPL-2.0-or-later.
 * Native engine content installation belongs to the Pinstant store.
 */
#include "quakedef.h"
#include "content/addons.h"
void Addons_Init(void){}
void Addons_Shutdown(void){}
void Addons_Poll(void){}
const char *Addons_SourceName(int source){(void)source;return "Pinstant Store";}
const addon_t *Addons_List(int source,int *count){(void)source;if(count)*count=0;return NULL;}
const char *Addons_Message(void){return "Install game content from the Pinstant store.";}
const char *Addons_Installing(void){return NULL;}
int Addons_Progress(void){return 0;}
const filelist_item_t *Addons_FindInstalled(const addon_t *addon){(void)addon;return NULL;}
int Addons_InstalledInfo(const char *dir,char *version,size_t size,char revision[17]){(void)dir;if(version&&size)version[0]=0;if(revision)revision[0]=0;return 0;}
qboolean Addons_UpdateAvailable(const addon_t *addon){(void)addon;return false;}
qboolean Addons_Install(const addon_t *addon){(void)addon;return false;}
void Addons_Cancel(void){}
unsigned int Addons_Revision(void){return 0;}
