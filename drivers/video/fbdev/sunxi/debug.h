#ifndef __DEBUG_H__
#define __DEBUG_H__

#define DEBUGLEVEL_ERR       0
#define DEBUGLEVEL_WARN      1
#define DEBUGLEVEL_INF       2
#define DEBUGLEVEL_DBG       3
#define DEBUGLEVEL_DDBG      4
#define DEBUGLEVEL_FDBG      5

#define DEFAULT_DEBUGLEVEL   DEBUGLEVEL_INF

#undef ERR
#undef WARN
#undef INF
#undef DBG
#undef DDBG
#undef FDBG
#undef MASKDBG

#define ERR(x...)  {                           printk("[DISP]! " x); }
#define WARN(x...) { if (epdc_debuglevel >= 1) printk("[DISP]! " x); }
#define INF(x...)  { if (epdc_debuglevel >= 2) printk("[DISP]  " x); }
#define DBG(x...)  { if (epdc_debuglevel >= 3) printk("[DISP]. " x); }
#define DDBG(x...) { if (epdc_debuglevel >= 4) printk("[DISP]: " x); }
#define FDBG(x...) { if (epdc_debuglevel >= 5) printk("[DISP]* " x); }
#define MASKDBG(x...) { if (epdc_debuglevel >= 1) printk("[DISP]  " x); }

#define DE_WRN  WARN
#define DE_INF  INF

#define WF_DBG  DBG
#define WF_INFO INF
#define WF_WRN  WARN
#define WF_ERR  ERR

#define CHECK_PARAM_NOT_NULL(p) do { if (p == NULL) { ERR("%s: %s is null!\n", __func__, #p); return -1; } } while (0)

extern int epdc_enabled;
extern int epdc_debuglevel;
extern int epdc_dump_updates;
extern int epdc_override_mode;

#endif
