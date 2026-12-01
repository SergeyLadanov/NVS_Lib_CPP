#ifndef __NVS_LOG_H__
#define __NVS_LOG_H__

#include "NVS_Config.h"

#if NVS_CONF_DEBUG
#include "NVS_Tinylog.hpp"
#define NVS_LOG(...) TINYLOG_PRINT(__VA_ARGS__)
#else
#define NVS_LOG(...) ((void)0)
#endif

#endif /* __NVS_LOG_H__ */
