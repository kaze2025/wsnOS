/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_slice.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"

#if ( CONFIG_MEM_MANAGE > 0 )

WSN_VOID wsn_mem_test()
{
	WSN_U8 *base[25], *base1;
	
	base[0] = wsn_mem_alloc( 19 );
    wsn_printf(" alloc size : 19 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[0] );
	wsn_mem_printf();
	base[1] = wsn_mem_alloc( 512 );
    wsn_printf(" alloc size : 512 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[1] );
	wsn_mem_printf();
	base[2] = wsn_mem_alloc( 125 );
    wsn_printf(" alloc size : 125 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[2] );
	wsn_mem_printf();
	base[3] = wsn_mem_alloc( 5 );
    wsn_printf(" alloc size : 5 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[3] );
	wsn_mem_printf();
	base[4] = wsn_mem_alloc( 1 );
    wsn_printf(" alloc size : 1 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[4] );
	wsn_mem_printf();   
	base[5] = wsn_mem_alloc( 3310 );
    wsn_printf(" alloc size : 3310 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[5] );
	wsn_mem_printf();  

    wsn_mem_free( &base[1] ); 
    wsn_printf(" free size : 512; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[1] );
	wsn_mem_printf(); 

	base[1] = wsn_mem_alloc( 4589 );
    wsn_printf(" alloc size : 4589 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[1] );
	wsn_mem_printf();  

	base[9] = wsn_mem_alloc( 1044 );
    wsn_printf(" alloc size : 1044 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[9] );
	wsn_mem_printf();  	

    wsn_mem_free( &base[4] ); 
    wsn_printf(" free size : 1; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[4] );
	wsn_mem_printf(); 


    wsn_mem_free( &base[5] ); 
    wsn_printf(" free size : 3310; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[5] );
	wsn_mem_printf(); 

    wsn_mem_free( &base[1] ); 
    wsn_printf(" free size : 4589; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[1] );
	wsn_mem_printf(); 

	base[7] = wsn_mem_alloc( 1024 );
    wsn_printf(" alloc size : 1024 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[7] );
	wsn_mem_printf();  

	wsn_mem_free( &base[9] ); 
    wsn_printf(" free size : 1044; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[1] );
	wsn_mem_printf(); 



    wsn_mem_free( &base[3] ); 
    wsn_printf(" free size : 5; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[3] );
	wsn_mem_printf(); 

    base1 =  wsn_mem_alloc( 1025 );
    wsn_printf(" alloc size : 1025 ; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base1 );
	wsn_mem_printf();

    wsn_mem_free( &base[2] ); 
    wsn_printf(" free size : 125; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[2] );
	wsn_mem_printf(); 

    wsn_mem_free( &base[0] ); 
    wsn_printf(" free size : 19; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[0] );
	wsn_mem_printf(); 

    wsn_mem_free( &base1  );
    wsn_printf(" free size : 1025; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base1 );
	wsn_mem_printf(); 

	wsn_mem_free( &base[7] ); 
    wsn_printf(" free size : 1024; address : %llu \r\n", (unsigned long long)(WSN_ADDR)base[7] );
	wsn_mem_printf(); 

}

#endif


