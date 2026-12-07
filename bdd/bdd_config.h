/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: bdd_config.h
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/

#ifndef BDD_CONFIG_H_
#define BDD_CONFIG_H_

#if ( CONFIG_BDD_PATTERN > 0 )
#define CONFIG_SD_SPI			0		//可由用户修改
#else
#define CONFIG_SD_SPI			0		//不可修改
#endif


#endif /* BDD_CONFIG_H_ */

