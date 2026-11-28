// Document modified at : Thursday, November 04, 2010 4:44:03 AM , by user : Pavel Sokolov , from computer : CREA7OR
/*++

  Copyright (c) 1989-2002  Microsoft Corporation
  Module Name:
  mspyLog.c
  
	Abstract:
	This module contains functions used to retrieve and see the log records
	recorded by MiniSpy.sys.
		  
			Environment:
			User mode
			
--*/

#include <DriverSpecs.h>
__user_code

#include <stdio.h>
#include <windows.h>
#include <stdlib.h>
#include <wchar.h>
#include <winioctl.h>
#include "mspyLog.h"

#define TIME_BUFFER_LENGTH 20
#define TIME_ERROR		   "time error"

#define POLL_INTERVAL	200 	// 200 milliseconds


/*++

  Routine Description:
  
	If this is a mount point reparse point, move the given name string to the
	correct position in the log record structure so it will be displayed
	by the common routines.
	
	  Arguments:
	  
		logRecord - The log record to update
		
		  Return Value:
		  
			TRUE - if this is a mount point reparse point
			FALSE - otherwise
			
			  --*/
			  BOOLEAN TranslateFileTag( __in PLOG_RECORD logRecord	 )
{
	PFLT_TAG_DATA_BUFFER TagData;
	ULONG Length, offset, available;
	ULONG pathOffset = FIELD_OFFSET(FLT_TAG_DATA_BUFFER, MountPointReparseBuffer.PathBuffer);
	
	// The reparse data structure starts in the NAME field, point to it.
	TagData = (PFLT_TAG_DATA_BUFFER) &logRecord->Name[0];
	
	//	See if MOUNT POINT tag
	available = logRecord->Length - FIELD_OFFSET(LOG_RECORD, Name);
	if (available >= pathOffset && TagData->FileTag == IO_REPARSE_TAG_MOUNT_POINT)
	{
		
		//	calculate how much to copy
		Length = TagData->MountPointReparseBuffer.SubstituteNameLength;
		offset = TagData->MountPointReparseBuffer.SubstituteNameOffset;
		if ((offset | Length) % sizeof(WCHAR) || offset > available - pathOffset ||
			Length > available - pathOffset - offset)
			return FALSE;
		
		//	Position the reparse name at the proper position in the buffer.
		//	Note that we are doing an overlapped copy
		MoveMemory( logRecord->Name, (PCHAR)TagData + pathOffset + offset, Length );
		
		logRecord->Name[Length/sizeof(WCHAR)] = UNICODE_NULL;
		return TRUE;
	}
	
	return FALSE;
}


/*++

  Routine Description:
  
	This runs as a separate thread.  Its job is to retrieve log records
	from the filter and then output them
	
	  Arguments:
	  
		lpParameter - Contains context structure for synchronizing with the
		main program thread.
		
		  Return Value:
		  
			The thread successfully terminated
			
--*/
DWORD WINAPI RetrieveLogRecords(	 __in LPVOID lpParameter	)
{
	PLOG_CONTEXT context = (PLOG_CONTEXT)lpParameter;
	DWORD bytesReturned = 0;
	DWORD used;
	PVOID alignedBuffer[BUFFER_SIZE/sizeof( PVOID )];
	PCHAR buffer = (PCHAR) alignedBuffer;
	HRESULT hResult;
	PLOG_RECORD pLogRecord;
	PRECORD_DATA pRecordData;
	COMMAND_MESSAGE commandMessage;
	
	//printf("Log: Starting up\n");
	
#pragma warning(push)
#pragma warning(disable:4127) // conditional expression is constant
	
	while (TRUE) 
	{
		
#pragma warning(pop)
		
		//	Check to see if we should shut down.
		if (InterlockedCompareExchange(&context->CleaningUp, 0, 0))
		{
			break;
		}
		
		//	Request log data from MiniSpy.
		commandMessage.Command = GetMiniSpyLog;
		
		hResult = FilterSendMessage( context->Port, &commandMessage, sizeof( COMMAND_MESSAGE ), buffer, sizeof(alignedBuffer), &bytesReturned );
		
		if (IS_ERROR( hResult )) 
		{
			if (HRESULT_FROM_WIN32( ERROR_INVALID_HANDLE ) == hResult) 
			{
				printf( "The kernel component of minispy has unloaded. Exiting\n" );
				ExitProcess( 0 );
			}
			else
			{
				if (hResult != HRESULT_FROM_WIN32( ERROR_NO_MORE_ITEMS )) 
				{
					printf( "UNEXPECTED ERROR received: %x\n", hResult );
				}
				Sleep( POLL_INTERVAL );
			}
			continue;
		}
		
		//	Buffer is filled with a series of LOG_RECORD structures, one
		//	right after another.  Each LOG_RECORD says how long it is, so
		//	we know where the next LOG_RECORD begins.
		pLogRecord = (PLOG_RECORD) buffer;
		used = 0;
		
		//	Logic to write record to screen and/or file
		for (;;) 
		{
			if (bytesReturned > sizeof(alignedBuffer) || bytesReturned-used < (ULONG)FIELD_OFFSET(LOG_RECORD,Name))
			{
				break;
			}
			
			if (pLogRecord->Length < (sizeof(LOG_RECORD)+sizeof(WCHAR)))
			{
				printf( "UNEXPECTED LOG_RECORD length: %lu\n", pLogRecord->Length );
				break;
			}
			
			if (pLogRecord->Length > bytesReturned - used || pLogRecord->Length % sizeof(PVOID))
			{
				printf( "UNEXPECTED LOG_RECORD size: used=%d bytesReturned=%d\n", used, bytesReturned);
				break;
			}
			used += pLogRecord->Length;
			
			pRecordData = &pLogRecord->Data;
			
			//	See if a reparse point entry
			if (FlagOn(pLogRecord->RecordType,RECORD_TYPE_FILETAG)) 
			{
				if (!TranslateFileTag( pLogRecord ))
				{
					// If this is a reparse point that can't be interpreted, move on.
					pLogRecord = (PLOG_RECORD)Add2Ptr(pLogRecord,pLogRecord->Length);
					continue;
				}
			}
			
			if (!wmemchr(pLogRecord->Name, L'\0', (pLogRecord->Length - FIELD_OFFSET(LOG_RECORD, Name)) / sizeof(WCHAR)))
				break;
			if (context->LogToScreen) 
			{
				ScreenDump( pLogRecord->SequenceNumber, pLogRecord->Name, pRecordData );
			}
			
			EnterCriticalSection(&context->FileLock);
			if (context->LogToFile) 
			{
				FileDump( pLogRecord->SequenceNumber, pLogRecord->Name, pRecordData, context->OutputFile );
			}
			
			//	The RecordType could also designate that we are out of memory
			//	or hit our program defined memory limit, so check for these
			//	cases.
			if (FlagOn(pLogRecord->RecordType,RECORD_TYPE_FLAG_OUT_OF_MEMORY)) 
			{
				if (context->LogToScreen) 
				{
					printf( "M:  %08X System Out of Memory\n", pLogRecord->SequenceNumber );
				}
				
				if (context->LogToFile) 
				{
					fprintf( context->OutputFile, "M:\t0x%08X\tSystem Out of Memory\n", pLogRecord->SequenceNumber );
				}
				
			} 
			else if (FlagOn(pLogRecord->RecordType,RECORD_TYPE_FLAG_EXCEED_MEMORY_ALLOWANCE)) 
			{
				if (context->LogToScreen) 
				{
					printf( "M:  %08X Exceeded Mamimum Allowed Memory Buffers\n", pLogRecord->SequenceNumber );
				}
				
				if (context->LogToFile) 
				{
					fprintf( context->OutputFile, "M:\t0x%08X\tExceeded Mamimum Allowed Memory Buffers\n", pLogRecord->SequenceNumber );
				}
			}
			
			LeaveCriticalSection(&context->FileLock);
			// Move to next LOG_RECORD
			pLogRecord = (PLOG_RECORD)Add2Ptr(pLogRecord,pLogRecord->Length);
		}
		
		//	If we didn't get any data, pause for 1/2 second
		if (bytesReturned == 0) 
		{
			Sleep( POLL_INTERVAL );
		}
	}
	
	printf( "Log: Shutting down\n" );
	printf( "Log: All done\n" );
	return 0;
}


/*++

	Routine Description:
	Display the operation code
	
	Arguments:
	  
	MajorCode - Major function code of operation
		
	MinorCode - Minor function code of operation
		  
	OutputFile - If writing to a file (not the screen) the handle for that file
			
	PrintMajorCode - Only used when printing to the display:
	TRUE - if we want to display the MAJOR CODE
	FALSE - if we want to display the MINOR code
			  
	Return Value:
	None
				  
--*/
void PrintIrpCode(	   __in UCHAR MajorCode,	__in UCHAR MinorCode,	 __in_opt FILE *OutputFile,    __in BOOLEAN PrintMajorCode)
{
	CHAR *irpMajorString, *irpMinorString = NULL;
	CHAR errorBuf[128];
	
	switch (MajorCode) 
	{
	case IRP_MJ_CREATE:
		irpMajorString = IRP_MJ_CREATE_STRING;
		break;
	case IRP_MJ_CREATE_NAMED_PIPE:
		irpMajorString = IRP_MJ_CREATE_NAMED_PIPE_STRING;
		break;
	case IRP_MJ_CLOSE:
		irpMajorString = IRP_MJ_CLOSE_STRING;
		break;
	case IRP_MJ_READ:
		irpMajorString = IRP_MJ_READ_STRING;

		switch (MinorCode) 
		{
		case IRP_MN_NORMAL:
			irpMinorString = IRP_MN_NORMAL_STRING;
			break;
		case IRP_MN_DPC:
			irpMinorString = IRP_MN_DPC_STRING;
			break;
		case IRP_MN_MDL:
			irpMinorString = IRP_MN_MDL_STRING;
			break;
		case IRP_MN_COMPLETE:
			irpMinorString = IRP_MN_COMPLETE_STRING;
			break;
		case IRP_MN_COMPRESSED:
			irpMinorString = IRP_MN_COMPRESSED_STRING;
			break;
		case IRP_MN_MDL_DPC:
			irpMinorString = IRP_MN_MDL_DPC_STRING;
			break;
		case IRP_MN_COMPLETE_MDL:
			irpMinorString = IRP_MN_COMPLETE_MDL_STRING;
			break;
		case IRP_MN_COMPLETE_MDL_DPC:
			irpMinorString = IRP_MN_COMPLETE_MDL_DPC_STRING;
			break;
		default:
			sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
			irpMinorString = errorBuf;
		}
		break;
		
	case IRP_MJ_WRITE:
		irpMajorString = IRP_MJ_WRITE_STRING;
	
		switch (MinorCode) 
		{
			case IRP_MN_NORMAL:
				irpMinorString = IRP_MN_NORMAL_STRING;
				break;
			case IRP_MN_DPC:
				irpMinorString = IRP_MN_DPC_STRING;
				break;
			case IRP_MN_MDL:
				irpMinorString = IRP_MN_MDL_STRING;
				break;
			case IRP_MN_COMPLETE:
				irpMinorString = IRP_MN_COMPLETE_STRING;
				break;
			case IRP_MN_COMPRESSED:
				irpMinorString = IRP_MN_COMPRESSED_STRING;
				break;
			case IRP_MN_MDL_DPC:
				irpMinorString = IRP_MN_MDL_DPC_STRING;
				break;
			case IRP_MN_COMPLETE_MDL:
				irpMinorString = IRP_MN_COMPLETE_MDL_STRING;
				break;
			case IRP_MN_COMPLETE_MDL_DPC:
				irpMinorString = IRP_MN_COMPLETE_MDL_DPC_STRING;
				break;
			default:
				sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
				irpMinorString = errorBuf;
		}
		break;
			
	case IRP_MJ_QUERY_INFORMATION:
		irpMajorString = IRP_MJ_QUERY_INFORMATION_STRING;
		break;
	case IRP_MJ_SET_INFORMATION:
		irpMajorString = IRP_MJ_SET_INFORMATION_STRING;
		break;
	case IRP_MJ_QUERY_EA:
		irpMajorString = IRP_MJ_QUERY_EA_STRING;
		break;
	case IRP_MJ_SET_EA:
		irpMajorString = IRP_MJ_SET_EA_STRING;
		break;
	case IRP_MJ_FLUSH_BUFFERS:
		irpMajorString = IRP_MJ_FLUSH_BUFFERS_STRING;
		break;
	case IRP_MJ_QUERY_VOLUME_INFORMATION:
		irpMajorString = IRP_MJ_QUERY_VOLUME_INFORMATION_STRING;
		break;
	case IRP_MJ_SET_VOLUME_INFORMATION:
		irpMajorString = IRP_MJ_SET_VOLUME_INFORMATION_STRING;
		break;
	case IRP_MJ_DIRECTORY_CONTROL:
		irpMajorString = IRP_MJ_DIRECTORY_CONTROL_STRING;

		switch (MinorCode) 
		{
			case IRP_MN_QUERY_DIRECTORY:
				irpMinorString = IRP_MN_QUERY_DIRECTORY_STRING;
				break;
			case IRP_MN_NOTIFY_CHANGE_DIRECTORY:
				irpMinorString = IRP_MN_NOTIFY_CHANGE_DIRECTORY_STRING;
				break;
			default:
				sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
				irpMinorString = errorBuf;
		}
		break;
				
	case IRP_MJ_FILE_SYSTEM_CONTROL:
		irpMajorString = IRP_MJ_FILE_SYSTEM_CONTROL_STRING;

		switch (MinorCode) 
		{
			case IRP_MN_USER_FS_REQUEST:
				irpMinorString = IRP_MN_USER_FS_REQUEST_STRING;
				break;
			case IRP_MN_MOUNT_VOLUME:
				irpMinorString = IRP_MN_MOUNT_VOLUME_STRING;
				break;
			case IRP_MN_VERIFY_VOLUME:
				irpMinorString = IRP_MN_VERIFY_VOLUME_STRING;
				break;
			case IRP_MN_LOAD_FILE_SYSTEM:
				irpMinorString = IRP_MN_LOAD_FILE_SYSTEM_STRING;
				break;
			case IRP_MN_TRACK_LINK:
				irpMinorString = IRP_MN_TRACK_LINK_STRING;
				break;
			default:
				sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
				irpMinorString = errorBuf;
		}
		break;
					
	case IRP_MJ_DEVICE_CONTROL:
		irpMajorString = IRP_MJ_DEVICE_CONTROL_STRING;
	
		switch (MinorCode) 
		{
			case IRP_MN_SCSI_CLASS:
				irpMinorString = IRP_MN_SCSI_CLASS_STRING;
				break;
			default:
				sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
				irpMinorString = errorBuf;
		}
		break;
						
	case IRP_MJ_INTERNAL_DEVICE_CONTROL:
		irpMajorString = IRP_MJ_INTERNAL_DEVICE_CONTROL_STRING;
		break;
	case IRP_MJ_SHUTDOWN:
		irpMajorString = IRP_MJ_SHUTDOWN_STRING;
		break;
	case IRP_MJ_LOCK_CONTROL:
		irpMajorString = IRP_MJ_LOCK_CONTROL_STRING;
	
		switch (MinorCode) 
		{
			case IRP_MN_LOCK:
				irpMinorString = IRP_MN_LOCK_STRING;
				break;
			case IRP_MN_UNLOCK_SINGLE:
				irpMinorString = IRP_MN_UNLOCK_SINGLE_STRING;
				break;
			case IRP_MN_UNLOCK_ALL:
				irpMinorString = IRP_MN_UNLOCK_ALL_STRING;
				break;
			case IRP_MN_UNLOCK_ALL_BY_KEY:
				irpMinorString = IRP_MN_UNLOCK_ALL_BY_KEY_STRING;
				break;
			default:
				sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
				irpMinorString = errorBuf;
		}
		break;
							
	case IRP_MJ_CLEANUP:
		irpMajorString = IRP_MJ_CLEANUP_STRING;
		break;
	case IRP_MJ_CREATE_MAILSLOT:
		irpMajorString = IRP_MJ_CREATE_MAILSLOT_STRING;
		break;
	case IRP_MJ_QUERY_SECURITY:
		irpMajorString = IRP_MJ_QUERY_SECURITY_STRING;
		break;
	case IRP_MJ_SET_SECURITY:
		irpMajorString = IRP_MJ_SET_SECURITY_STRING;
		break;
	case IRP_MJ_POWER:
		irpMajorString = IRP_MJ_POWER_STRING;
	
		switch (MinorCode) 
		{
			case IRP_MN_WAIT_WAKE:
				irpMinorString = IRP_MN_WAIT_WAKE_STRING;
				break;
			case IRP_MN_POWER_SEQUENCE:
				irpMinorString = IRP_MN_POWER_SEQUENCE_STRING;
				break;
			case IRP_MN_SET_POWER:
				irpMinorString = IRP_MN_SET_POWER_STRING;
				break;
			case IRP_MN_QUERY_POWER:
				irpMinorString = IRP_MN_QUERY_POWER_STRING;
				break;
			default :
				sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
				irpMinorString = errorBuf;
		}
		break;
								
	case IRP_MJ_SYSTEM_CONTROL:
		irpMajorString = IRP_MJ_SYSTEM_CONTROL_STRING;
	
		switch (MinorCode) 
		{
			case IRP_MN_QUERY_ALL_DATA:
				irpMinorString = IRP_MN_QUERY_ALL_DATA_STRING;
				break;
			case IRP_MN_QUERY_SINGLE_INSTANCE:
				irpMinorString = IRP_MN_QUERY_SINGLE_INSTANCE_STRING;
				break;
			case IRP_MN_CHANGE_SINGLE_INSTANCE:
				irpMinorString = IRP_MN_CHANGE_SINGLE_INSTANCE_STRING;
				break;
			case IRP_MN_CHANGE_SINGLE_ITEM:
				irpMinorString = IRP_MN_CHANGE_SINGLE_ITEM_STRING;
				break;
			case IRP_MN_ENABLE_EVENTS:
				irpMinorString = IRP_MN_ENABLE_EVENTS_STRING;
				break;
			case IRP_MN_DISABLE_EVENTS:
				irpMinorString = IRP_MN_DISABLE_EVENTS_STRING;
				break;
			case IRP_MN_ENABLE_COLLECTION:
				irpMinorString = IRP_MN_ENABLE_COLLECTION_STRING;
				break;
			case IRP_MN_DISABLE_COLLECTION:
				irpMinorString = IRP_MN_DISABLE_COLLECTION_STRING;
				break;
			case IRP_MN_REGINFO:
				irpMinorString = IRP_MN_REGINFO_STRING;
				break;
			case IRP_MN_EXECUTE_METHOD:
				irpMinorString = IRP_MN_EXECUTE_METHOD_STRING;
				break;
			default :
				sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
				irpMinorString = errorBuf;
		}
		break;
									
	case IRP_MJ_DEVICE_CHANGE:
		irpMajorString = IRP_MJ_DEVICE_CHANGE_STRING;
		break;
	case IRP_MJ_QUERY_QUOTA:
		irpMajorString = IRP_MJ_QUERY_QUOTA_STRING;
		break;
	case IRP_MJ_SET_QUOTA:
		irpMajorString = IRP_MJ_SET_QUOTA_STRING;
		break;
	case IRP_MJ_PNP:
		irpMajorString = IRP_MJ_PNP_STRING;
	
		switch (MinorCode) 
		{
			case IRP_MN_START_DEVICE:
				irpMinorString = IRP_MN_START_DEVICE_STRING;
				break;
			case IRP_MN_QUERY_REMOVE_DEVICE:
				irpMinorString = IRP_MN_QUERY_REMOVE_DEVICE_STRING;
				break;
			case IRP_MN_REMOVE_DEVICE:
				irpMinorString = IRP_MN_REMOVE_DEVICE_STRING;
				break;
			case IRP_MN_CANCEL_REMOVE_DEVICE:
				irpMinorString = IRP_MN_CANCEL_REMOVE_DEVICE_STRING;
				break;
			case IRP_MN_STOP_DEVICE:
				irpMinorString = IRP_MN_STOP_DEVICE_STRING;
				break;
			case IRP_MN_QUERY_STOP_DEVICE:
				irpMinorString = IRP_MN_QUERY_STOP_DEVICE_STRING;
				break;
			case IRP_MN_CANCEL_STOP_DEVICE:
				irpMinorString = IRP_MN_CANCEL_STOP_DEVICE_STRING;
				break;
			case IRP_MN_QUERY_DEVICE_RELATIONS:
				irpMinorString = IRP_MN_QUERY_DEVICE_RELATIONS_STRING;
				break;
			case IRP_MN_QUERY_INTERFACE:
				irpMinorString = IRP_MN_QUERY_INTERFACE_STRING;
				break;
			case IRP_MN_QUERY_CAPABILITIES:
				irpMinorString = IRP_MN_QUERY_CAPABILITIES_STRING;
				break;
			case IRP_MN_QUERY_RESOURCES:
				irpMinorString = IRP_MN_QUERY_RESOURCES_STRING;
				break;
			case IRP_MN_QUERY_RESOURCE_REQUIREMENTS:
				irpMinorString = IRP_MN_QUERY_RESOURCE_REQUIREMENTS_STRING;
				break;
			case IRP_MN_QUERY_DEVICE_TEXT:
				irpMinorString = IRP_MN_QUERY_DEVICE_TEXT_STRING;
				break;
			case IRP_MN_FILTER_RESOURCE_REQUIREMENTS:
				irpMinorString = IRP_MN_FILTER_RESOURCE_REQUIREMENTS_STRING;
				break;
			case IRP_MN_READ_CONFIG:
				irpMinorString = IRP_MN_READ_CONFIG_STRING;
				break;
			case IRP_MN_WRITE_CONFIG:
				irpMinorString = IRP_MN_WRITE_CONFIG_STRING;
				break;
			case IRP_MN_EJECT:
				irpMinorString = IRP_MN_EJECT_STRING;
				break;
			case IRP_MN_SET_LOCK:
				irpMinorString = IRP_MN_SET_LOCK_STRING;
				break;
			case IRP_MN_QUERY_ID:
				irpMinorString = IRP_MN_QUERY_ID_STRING;
				break;
			case IRP_MN_QUERY_PNP_DEVICE_STATE:
				irpMinorString = IRP_MN_QUERY_PNP_DEVICE_STATE_STRING;
				break;
			case IRP_MN_QUERY_BUS_INFORMATION:
				irpMinorString = IRP_MN_QUERY_BUS_INFORMATION_STRING;
				break;
			case IRP_MN_DEVICE_USAGE_NOTIFICATION:
				irpMinorString = IRP_MN_DEVICE_USAGE_NOTIFICATION_STRING;
				break;
			case IRP_MN_SURPRISE_REMOVAL:
				irpMinorString = IRP_MN_SURPRISE_REMOVAL_STRING;
				break;
			case IRP_MN_QUERY_LEGACY_BUS_INFORMATION:
				irpMinorString = IRP_MN_QUERY_LEGACY_BUS_INFORMATION_STRING;
				break;
			default :
				sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp minor code (%u)",MinorCode);
				irpMinorString = errorBuf;
		}
		break;
										
										
	case IRP_MJ_ACQUIRE_FOR_SECTION_SYNCHRONIZATION:
		irpMajorString = IRP_MJ_ACQUIRE_FOR_SECTION_SYNCHRONIZATION_STRING;
		break;											
	case IRP_MJ_RELEASE_FOR_SECTION_SYNCHRONIZATION:
		irpMajorString = IRP_MJ_RELEASE_FOR_SECTION_SYNCHRONIZATION_STRING;
		break;		
	case IRP_MJ_ACQUIRE_FOR_MOD_WRITE:
		irpMajorString = IRP_MJ_ACQUIRE_FOR_MOD_WRITE_STRING;
		break;		
	case IRP_MJ_RELEASE_FOR_MOD_WRITE:
		irpMajorString = IRP_MJ_RELEASE_FOR_MOD_WRITE_STRING;
		break;		
	case IRP_MJ_ACQUIRE_FOR_CC_FLUSH:
		irpMajorString = IRP_MJ_ACQUIRE_FOR_CC_FLUSH_STRING;
		break;		
	case IRP_MJ_RELEASE_FOR_CC_FLUSH:
		irpMajorString = IRP_MJ_RELEASE_FOR_CC_FLUSH_STRING;
		break;		
	case IRP_MJ_NOTIFY_STREAM_FO_CREATION:
		irpMajorString = IRP_MJ_NOTIFY_STREAM_FO_CREATION_STRING;
		break;		
	case IRP_MJ_FAST_IO_CHECK_IF_POSSIBLE:
		irpMajorString = IRP_MJ_FAST_IO_CHECK_IF_POSSIBLE_STRING;
		break;		
	case IRP_MJ_NETWORK_QUERY_OPEN:
		irpMajorString = IRP_MJ_NETWORK_QUERY_OPEN_STRING;
		break;		
	case IRP_MJ_MDL_READ:
		irpMajorString = IRP_MJ_MDL_READ_STRING;
		break;		
	case IRP_MJ_MDL_READ_COMPLETE:
		irpMajorString = IRP_MJ_MDL_READ_COMPLETE_STRING;
		break;		
	case IRP_MJ_PREPARE_MDL_WRITE:
		irpMajorString = IRP_MJ_PREPARE_MDL_WRITE_STRING;
		break;		
	case IRP_MJ_MDL_WRITE_COMPLETE:
		irpMajorString = IRP_MJ_MDL_WRITE_COMPLETE_STRING;
		break;		
	case IRP_MJ_VOLUME_MOUNT:
		irpMajorString = IRP_MJ_VOLUME_MOUNT_STRING;
		break;		
	case IRP_MJ_VOLUME_DISMOUNT:
		irpMajorString = IRP_MJ_VOLUME_DISMOUNT_STRING;
		break;		
	case IRP_MJ_TRANSACTION_NOTIFY:
		irpMajorString = IRP_MJ_TRANSACTION_NOTIFY_STRING;
		switch (MinorCode) 
		{
		case 0:
			irpMinorString = TRANSACTION_BEGIN;
			break;
		case TRANSACTION_NOTIFY_PREPREPARE_CODE:
			irpMinorString = TRANSACTION_NOTIFY_PREPREPARE_STRING;
			break;
		case TRANSACTION_NOTIFY_PREPARE_CODE:
			irpMinorString = TRANSACTION_NOTIFY_PREPARE_STRING;
			break;
		case TRANSACTION_NOTIFY_COMMIT_CODE:
			irpMinorString = TRANSACTION_NOTIFY_COMMIT_STRING;
			break;
		case TRANSACTION_NOTIFY_COMMIT_FINALIZE_CODE:
			irpMinorString = TRANSACTION_NOTIFY_COMMIT_FINALIZE_STRING;
			break;
		case TRANSACTION_NOTIFY_ROLLBACK_CODE:
			irpMinorString = TRANSACTION_NOTIFY_ROLLBACK_STRING;
			break;
		case TRANSACTION_NOTIFY_PREPREPARE_COMPLETE_CODE:
			irpMinorString = TRANSACTION_NOTIFY_PREPREPARE_COMPLETE_STRING;
			break;
		case TRANSACTION_NOTIFY_PREPARE_COMPLETE_CODE:
			irpMinorString = TRANSACTION_NOTIFY_COMMIT_COMPLETE_STRING;
			break;
		case TRANSACTION_NOTIFY_ROLLBACK_COMPLETE_CODE:
			irpMinorString = TRANSACTION_NOTIFY_ROLLBACK_COMPLETE_STRING;
			break;
		case TRANSACTION_NOTIFY_RECOVER_CODE:
			irpMinorString = TRANSACTION_NOTIFY_RECOVER_STRING;
			break;
		case TRANSACTION_NOTIFY_SINGLE_PHASE_COMMIT_CODE:
			irpMinorString = TRANSACTION_NOTIFY_SINGLE_PHASE_COMMIT_STRING;
			break;
		case TRANSACTION_NOTIFY_DELEGATE_COMMIT_CODE:
			irpMinorString = TRANSACTION_NOTIFY_DELEGATE_COMMIT_STRING;
			break;
		case TRANSACTION_NOTIFY_RECOVER_QUERY_CODE:
			irpMinorString = TRANSACTION_NOTIFY_RECOVER_QUERY_STRING;
			break;
		case TRANSACTION_NOTIFY_ENLIST_PREPREPARE_CODE:
			irpMinorString = TRANSACTION_NOTIFY_ENLIST_PREPREPARE_STRING;
			break;
		case TRANSACTION_NOTIFY_LAST_RECOVER_CODE:
			irpMinorString = TRANSACTION_NOTIFY_LAST_RECOVER_STRING;
			break;
		case TRANSACTION_NOTIFY_INDOUBT_CODE:
			irpMinorString = TRANSACTION_NOTIFY_INDOUBT_STRING;
			break;
		case TRANSACTION_NOTIFY_PROPAGATE_PULL_CODE:
			irpMinorString = TRANSACTION_NOTIFY_PROPAGATE_PULL_STRING;
			break;
		case TRANSACTION_NOTIFY_PROPAGATE_PUSH_CODE:
			irpMinorString = TRANSACTION_NOTIFY_PROPAGATE_PUSH_STRING;
			break;
		case TRANSACTION_NOTIFY_MARSHAL_CODE:
			irpMinorString = TRANSACTION_NOTIFY_MARSHAL_STRING;
			break;
		case TRANSACTION_NOTIFY_ENLIST_MASK_CODE:
			irpMinorString = TRANSACTION_NOTIFY_ENLIST_MASK_STRING;
			break;
		default:
			sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Transaction notication code (%u)",MinorCode);
			irpMinorString = errorBuf;
		}
		break;
											
											
	default:
		sprintf_s(errorBuf,sizeof(errorBuf),"Unknown Irp major function (%d)",MajorCode);
		irpMajorString = errorBuf;
		break;
	}
	
	if (OutputFile) 
	{		
		if (irpMinorString) 
		{
			fprintf(OutputFile, "\t%-35s\t%-35s", irpMajorString, irpMinorString);
		} 
		else 
		{
			fprintf(OutputFile, "\t%-35s\t                                   ", irpMajorString);
		}
		
	} 
	else 
	{
		if (PrintMajorCode) 
		{
			printf("%-35s ", irpMajorString);
		} 
		else 
		{
			if (irpMinorString) 
			{
				printf("                                                                     %-35s\n",	irpMinorString);
			}
		}
	}
}


// The SsdSpy wire record has byte counts and a PID, but no timestamps,
// kernel object addresses, thread ID, or generic IRP arguments.
VOID FileDump(ULONG SequenceNumber, WCHAR CONST *Name, PRECORD_DATA RecordData, FILE *File)
{
	fprintf(File, "%08lx\tPID=%Iu\t", SequenceNumber, RecordData->ProcessId);
	PrintIrpCode(RecordData->CallbackMajorId, RecordData->CallbackMinorId, File, TRUE);
	fprintf(File, "\tflags=%08lx\tstatus=%08lx\twrite=%lu\tread=%I64u\t%ls\n",
		RecordData->IrpFlags, RecordData->Status, RecordData->WriteDataLength, RecordData->ReadDataLength, Name);
}

VOID ScreenDump(ULONG SequenceNumber, WCHAR CONST *Name, PRECORD_DATA RecordData)
{
	FileDump(SequenceNumber, Name, RecordData, stdout);
}
