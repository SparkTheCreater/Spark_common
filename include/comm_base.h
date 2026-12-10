/**
* \file    comm_log.h
* \brief   多平台通用基础头文件
* \author chenhao
*/
#ifndef __COMM_BASE_H__
#define __COMM_BASE_H__

#if defined(_WIN32)
#include <string>

#elif defined (__linux__)
#include <string>

#elif defined(__ANDROID__)

#elif defined(__APPLE__)
#else 

#endif
#endif

#endif