// Document modified at : Monday, January 31, 2011 5:23:24 PM , by user : Pavel Sokolov , from computer : CREA7OR
/*++

Copyright (c) 1989-2002  Microsoft Corporation

Module Name:

	mspyLib.c

Abstract:
	This contains library support routines for MiniSpy

Environment:

	Kernel mode

--*/

#include "mspyKern.h"

//---------------------------------------------------------------------------
//	Assign text sections for each routine.
//---------------------------------------------------------------------------

/*
#ifdef ALLOC_PRAGMA
	#pragma alloc_text(INIT, SpyReadDriverParameters)
#endif
*/

/*++

Routine Description:

	This routine has been written to convert a transaction notification code
	to an Irp minor code. This function is needed because RECORD_DATA has a
	UCHAR field for the Irp minor code whereas TxNotification is ULONG. As
	of now all this function does is compute log_base_2(TxNotification) + 1.
	That fits our need for now but might have to be evolved later. This
	function is intricately tied with the enumeration TRANSACTION_NOTIFICATION_CODES
	in mspyLog.h and the case statements related to transactions in the function
	PrintIrpCode (Minispy\User\mspyLog.c).

Arguments:

	TxNotification - The transaction notification received.

Return Value:

	0 if TxNotification is 0;
	log_base_2(TxNotification) + 1 otherwise.

--*/
UCHAR TxNotificationToMinorCode (__in ULONG TxNotification	)
{
	UCHAR count = 0;

	if (TxNotification == 0)
		return 0;

	//
	//	This assert verifies if no more than one flag is set
	//	in the TxNotification variable. TxNotification flags are
	//	supposed to be mutually exclusive. The assert below verifies
	//	if the value of TxNotification is a power of 2. If it is not
	//	then we will break.
	//

	ASSERT( !(( TxNotification ) & ( TxNotification - 1 )) );

	while (TxNotification) 
	{
		count++;
		TxNotification >>= 1;
		//
		//	If we hit this assert then we have more notification codes than
		//	can fit in a UCHAR. We need to revaluate our approach for
		//	storing minor codes now.
		//
		ASSERT( count != 0 );
	}

	return ( count );
}


//---------------------------------------------------------------------------
//					  Log Record allocation routines
//---------------------------------------------------------------------------


/*++

Routine Description:

	Allocates a new buffer from the MiniSpyData.FreeBufferList if there is
	enough memory to do so and we have not exceed our maximum buffer
	count.

	NOTE:  This code must be NON-PAGED because it can be called on the
		   paging path or at DPC level.

Arguments:

	RecordType - Receives information on what type of record was allocated.

Return Value:

	Pointer to the allocated buffer, or NULL if the allocation failed.

--*/
PRECORD_LIST SpyAllocateBuffer ( __out PULONG RecordType )
{
	PVOID newBuffer;
	ULONG newRecordType = RECORD_TYPE_NORMAL;

	//
	//	See if we have room to allocate more buffers
	//
	if (InterlockedIncrement( &MiniSpyData.RecordsAllocated ) <= MiniSpyData.MaxRecordsToAllocate)
	{
		newBuffer = ExAllocateFromNPagedLookasideList( &MiniSpyData.FreeBufferList );
		if (newBuffer == NULL) 
		{
			//
			//	We failed to allocate the memory.  Decrement our global count
			//	and return what type of memory we have.
			//
			InterlockedDecrement( &MiniSpyData.RecordsAllocated );
			newRecordType = RECORD_TYPE_FLAG_OUT_OF_MEMORY;
		}
	} 
	else 
	{
		//
		//	No more room to allocate memory, return we didn't get a buffer and why.
		//
		newRecordType = RECORD_TYPE_FLAG_EXCEED_MEMORY_ALLOWANCE;
		InterlockedDecrement( &MiniSpyData.RecordsAllocated );
		newBuffer = NULL;
	}

	*RecordType = newRecordType;
	return newBuffer;
}



/*++

Routine Description:

	Free an allocate buffer.

	NOTE:  This code must be NON-PAGED because it can be called on the
		   paging path or at DPC level.

Arguments:

	Buffer - The buffer to free.

Return Value:

	None.

--*/
VOID SpyFreeBuffer ( __in PVOID Buffer	)
{
	//
	//	Free the memory, update the counter
	//
	InterlockedDecrement( &MiniSpyData.RecordsAllocated );
	ExFreeToNPagedLookasideList( &MiniSpyData.FreeBufferList, Buffer );
}


//---------------------------------------------------------------------------
//					  Logging routines
//---------------------------------------------------------------------------


/*++

Routine Description:

	Allocates a new RECORD_LIST structure if there is enough memory to do so. A
	sequence number is updated for each request for a new record.

	NOTE:  This code must be NON-PAGED because it can be called on the
		   paging path or at DPC level.

Arguments:

	None

Return Value:

	Pointer to the RECORD_LIST allocated, or NULL if no memory is available.

--*/
PRECORD_LIST SpyNewRecord (	VOID )
{
	PRECORD_LIST newRecord;
	ULONG initialRecordType;

	//
	//	Allocate the buffer
	//
	newRecord = SpyAllocateBuffer( &initialRecordType );

	if (newRecord == NULL) 
	{
		//
		//	We could not allocate a record, see if the static buffer is
		//	in use.  If not, we will use it
		//
		if (!InterlockedExchange( &MiniSpyData.StaticBufferInUse, TRUE )) 
		{
			newRecord = (PRECORD_LIST)MiniSpyData.OutOfMemoryBuffer;
			initialRecordType |= RECORD_TYPE_FLAG_STATIC;
		}
	}

	//
	//	If we got a record (doesn't matter if it is static or not), init it
	//
	if (newRecord != NULL) 
	{
		//
		// Init the new record
		//
		newRecord->LogRecord.RecordType = initialRecordType;
		newRecord->LogRecord.Reserved = 0;
		newRecord->LogRecord.Length = sizeof(LOG_RECORD);
		newRecord->LogRecord.SequenceNumber = InterlockedIncrement( &MiniSpyData.LogSequenceNumber );
		RtlZeroMemory( &newRecord->LogRecord.Data, sizeof( RECORD_DATA ) );
	}

	return( newRecord );
}


/*++

Routine Description:

	Free the given buffer

	NOTE:  This code must be NON-PAGED because it can be called on the
		   paging path or at DPC level.

Arguments:

	Record - the buffer to free

Return Value:

	None.

--*/
// Keep long-name allocations inside the same nonpaged budget as 512-byte
// lookaside entries. Length is finalized before a record can be queued.
static LONG SpyRecordUnits( ULONG WireLength )
{
	return (LONG)((FIELD_OFFSET( RECORD_LIST, LogRecord ) + WireLength + RECORD_SIZE - 1) / RECORD_SIZE);
}

VOID SpyFreeRecord (__in PRECORD_LIST Record)
{
	if (FlagOn(Record->LogRecord.RecordType,RECORD_TYPE_FLAG_STATIC)) 
	{
		//
		// This was our static buffer, mark it available.
		//
		ASSERT(MiniSpyData.StaticBufferInUse);
		InterlockedExchange( &MiniSpyData.StaticBufferInUse, FALSE );
	} 
	else if (Record->LogRecord.Length > MAX_LOG_RECORD_LENGTH)
	{
		LONG units = SpyRecordUnits( Record->LogRecord.Length );
		ExFreePoolWithTag( Record, SPY_TAG );
		InterlockedExchangeAdd( &MiniSpyData.RecordsAllocated, -units );
	}
	else
	{
		SpyFreeBuffer( Record );
	}
}


/*++

Routine Description:

	Sets the given file name in the LogRecord.

	NOTE:  This code must be NON-PAGED because it can be called on the
		   paging path.

Arguments:

	LogRecord - The record in which to set the name.

	Name - The name to insert

Return Value:

	None.

--*/
PRECORD_LIST SpySetRecordName ( __inout PRECORD_LIST Record, __in PUNICODE_STRING Name )
{
	ULONG header = FIELD_OFFSET( LOG_RECORD, Name );
	ULONG length = (ULONG)ROUND_TO_SIZE( header + Name->Length + sizeof(WCHAR), sizeof(PVOID) );
	UNICODE_STRING unknown = RTL_CONSTANT_STRING( L"<NO NAME>" );
	if (length > MAX_LOG_RECORD_LENGTH)
	{
		PRECORD_LIST large = NULL;
		LONG units = SpyRecordUnits( length );
		LONG before = InterlockedExchangeAdd( &MiniSpyData.RecordsAllocated, units );
		if (before <= MiniSpyData.MaxRecordsToAllocate - units)
		{
			// ExAllocatePool2 is unavailable on early Windows 10 releases.
#pragma warning(suppress:4996)
			large = ExAllocatePoolWithTag( NonPagedPoolNx, FIELD_OFFSET( RECORD_LIST, LogRecord ) + length, SPY_TAG );
		}
		if (large != NULL)
		{
			RtlCopyMemory( &large->LogRecord, &Record->LogRecord, header );
			large->LogRecord.RecordType &= ~RECORD_TYPE_FLAG_STATIC;
			SpyFreeRecord( Record );
			Record = large;
		}
		else
		{
			InterlockedExchangeAdd( &MiniSpyData.RecordsAllocated, -units );
			Record->LogRecord.RecordType |= before <= MiniSpyData.MaxRecordsToAllocate - units ?
				RECORD_TYPE_FLAG_OUT_OF_MEMORY : RECORD_TYPE_FLAG_EXCEED_MEMORY_ALLOWANCE;
			Record->LogRecord.Reserved = 0;
			Name = &unknown;
			length = (ULONG)ROUND_TO_SIZE( header + Name->Length + sizeof(WCHAR), sizeof(PVOID) );
		}
	}
	Record->LogRecord.Length = length;
	RtlCopyMemory( Record->LogRecord.Name, Name->Buffer, Name->Length );
	RtlZeroMemory( (PCHAR)Record->LogRecord.Name + Name->Length, length - header - Name->Length );
	return Record;
}


/*++

Routine Description:

	This is called from the pre-operation callback routine to copy the
	necessary information into the log record.

	NOTE:  This code must be NON-PAGED because it can be called on the
		   paging path.

Arguments:

	Data - The Data structure that contains the information we want to record.

	FltObjects - Pointer to the io objects involved in this operation.

	RecordList - Where we want to save the data

Return Value:

	None.

--*/
VOID SpyLogPreOperationData( __in PFLT_CALLBACK_DATA Data,	__in PCFLT_RELATED_OBJECTS FltObjects,__inout PRECORD_LIST RecordList )
{
	PRECORD_DATA recordData = &RecordList->LogRecord.Data;
/*
	PDEVICE_OBJECT devObj;
	NTSTATUS status;

	status = FltGetDeviceObject(FltObjects->Volume,&devObj);
	if (NT_SUCCESS(status)) 
	{
		ObDereferenceObject(devObj);
	} 
	else 
	{
		devObj = NULL;
	}
*/
	//
	//	Save the information we want
	//
	recordData->CallbackMajorId = Data->Iopb->MajorFunction;
	if ( Data->Iopb->MajorFunction == IRP_MJ_WRITE )
	{
		recordData->WriteDataLength = Data->Iopb->Parameters.Write.Length;
	}
	else
	{
		recordData->WriteDataLength = 0;
	}
	recordData->CallbackMinorId = Data->Iopb->MinorFunction;
	recordData->IrpFlags		= Data->Iopb->IrpFlags;
	recordData->Flags			= Data->Flags;

//	recordData->DeviceObject	= (FILE_ID)devObj;
//	recordData->FileObject		= (FILE_ID)FltObjects->FileObject;
//	recordData->Transaction 	= (FILE_ID)FltObjects->Transaction;
	recordData->ProcessId		= (FILE_ID)FltGetRequestorProcessId( Data );
//	recordData->ThreadId		= (FILE_ID)PsGetCurrentThreadId();


//	recordData->Arg2 = Data->Iopb->Parameters.Others.Argument2;
//	recordData->Arg3 = Data->Iopb->Parameters.Others.Argument3;
//	recordData->Arg4 = Data->Iopb->Parameters.Others.Argument4;
//	recordData->Arg5 = Data->Iopb->Parameters.Others.Argument5;
//	recordData->Arg6.QuadPart = Data->Iopb->Parameters.Others.Argument6.QuadPart;

//	KeQuerySystemTime( &recordData->OriginatingTime );
}


/*++

Routine Description:

	This is called from the post-operation callback routine to copy the
	necessary information into the log record.

	NOTE:  This code must be NON-PAGED because it can be called on the
		   paging path or at DPC level.

Arguments:

	Data - The Data structure that contains the information we want to record.

	RecordList - Where we want to save the data

Return Value:

	None.

--*/
VOID SpyLogPostOperationData ( __in PFLT_CALLBACK_DATA Data, __inout PRECORD_LIST RecordList )
{
	PRECORD_DATA recordData = &RecordList->LogRecord.Data;
	recordData->Status = Data->IoStatus.Status;

	//	Report the bytes actually written, never more than were requested.
	if (recordData->CallbackMajorId == IRP_MJ_WRITE && Data->IoStatus.Information < recordData->WriteDataLength)
	{
		recordData->WriteDataLength = (ULONG)Data->IoStatus.Information;
	}
//	recordData->Information = Data->IoStatus.Information;
//	KeQuerySystemTime( &recordData->CompletionTime );
}


/*++

Routine Description:

	This routine logs the transaction notification.

Arguments:

	FltObjects - Pointer to the io objects involved in this operation.

	RecordList - Where we want to save the data

	TransactionNotification - Notification for this transaction.

Return Value:

	None.

--*/
VOID SpyLogTransactionNotify ( __in PCFLT_RELATED_OBJECTS FltObjects, __inout PRECORD_LIST RecordList, __in ULONG TransactionNotification )
{
	PRECORD_DATA recordData = &RecordList->LogRecord.Data;
	/*
	PDEVICE_OBJECT devObj;
	NTSTATUS status;

	status = FltGetDeviceObject(FltObjects->Volume,&devObj);
	if (NT_SUCCESS(status)) 
	{
		ObDereferenceObject(devObj);
	} 
	else 
	{
		devObj = NULL;
	}
*/
	recordData->CallbackMajorId = IRP_MJ_TRANSACTION_NOTIFY;
//	recordData->CallbackMinorId = TxNotificationToMinorCode(TransactionNotification);

//	recordData->DeviceObject	= (FILE_ID)devObj;
//	recordData->FileObject		= (FILE_ID)FltObjects->FileObject;
//	recordData->Transaction 	= (FILE_ID)FltObjects->Transaction;
	recordData->ProcessId		= (FILE_ID)PsGetCurrentProcessId();
//	recordData->ThreadId		= (FILE_ID)PsGetCurrentThreadId();

//	KeQuerySystemTime( &recordData->OriginatingTime );
}


/*++

Routine Description:

	This routine inserts the given log record into the list to be sent
	to the user mode application.

	NOTE:  This code must be NON-PAGED because it can be called on the
		   paging path or at DPC level and uses a spin-lock

Arguments:

	RecordList - The record to append to the MiniSpyData.OutputBufferList

Return Value:

	The function returns STATUS_SUCCESS.


--*/
VOID SpyLog ( __in PRECORD_LIST RecordList )
{
	KIRQL oldIrql;

	KeAcquireSpinLock(&MiniSpyData.OutputBufferLock, &oldIrql);
	if (RecordList->LogRecord.Data.ReadDataLength != (ULONG)MiniSpyData.SessionGeneration)
	{
		KeReleaseSpinLock(&MiniSpyData.OutputBufferLock, oldIrql);
		SpyFreeRecord( RecordList );
		return;
	}
	RecordList->LogRecord.Data.ReadDataLength = MiniSpyData.PendingReadBytes;
	MiniSpyData.PendingReadBytes = 0;
	InsertTailList(&MiniSpyData.OutputBufferList, &RecordList->List);
	KeReleaseSpinLock(&MiniSpyData.OutputBufferLock, oldIrql);
}


/*++

Routine Description:
	This function fills OutputBuffer with as many LOG_RECORDs as possible.
	The LOG_RECORDs are variable sizes and are tightly packed in the
	OutputBuffer.

	NOTE:  This code must be NON-PAGED because it uses a spin-lock.

Arguments:
	OutputBuffer - The user's buffer to fill with the log data we have
		collected

	OutputBufferLength - The size in bytes of OutputBuffer

	ReturnOutputBufferLength - The amount of data actually written into the
		OutputBuffer.

Return Value:
	STATUS_SUCCESS if some records were able to be written to the OutputBuffer.

	STATUS_NO_MORE_ENTRIES if we have no data to return.

	STATUS_BUFFER_TOO_SMALL if the OutputBuffer is too small to
		hold even one record and we have data to return.

--*/
NTSTATUS SpyGetLog ( __in ULONG Generation, __out_bcount_part(OutputBufferLength,*ReturnOutputBufferLength) PUCHAR OutputBuffer,  __in ULONG OutputBufferLength,  __out PULONG ReturnOutputBufferLength )
{
	LIST_ENTRY batch;
	PLIST_ENTRY pList;
	PLOG_RECORD pLogRecord;
	PRECORD_LIST pRecordList;
	ULONG batchLength = 0;
	ULONG recordsTaken = 0;
	ULONG bytesWritten = 0;
	NTSTATUS status = STATUS_SUCCESS;
	KIRQL oldIrql;
	BOOLEAN recordsAvailable;

	InitializeListHead( &batch );

	//
	//	Bound the work per spin-lock hold even for a large caller buffer.
	//	Copying to the user
	//	buffer can fault, so it must happen after the lock is released.
	//
	KeAcquireSpinLock( &MiniSpyData.OutputBufferLock, &oldIrql );

	if ((ULONG)MiniSpyData.SessionGeneration != Generation)
	{
		KeReleaseSpinLock( &MiniSpyData.OutputBufferLock, oldIrql );
		return STATUS_PORT_DISCONNECTED;
	}
	recordsAvailable = !IsListEmpty( &MiniSpyData.OutputBufferList );
	while (!IsListEmpty( &MiniSpyData.OutputBufferList ))
	{
		pRecordList = CONTAINING_RECORD( MiniSpyData.OutputBufferList.Flink, RECORD_LIST, List );
		pLogRecord = &pRecordList->LogRecord;

		//
		//	If no filename was set then make it into a NULL file name.
		//	We have to always start a new log record on a PVOID aligned boundary.
		//
		if (pLogRecord->Length == sizeof(LOG_RECORD))
		{
			pLogRecord->Length += ROUND_TO_SIZE( sizeof( UNICODE_NULL ), sizeof( PVOID ) );
			RtlZeroMemory( pLogRecord->Name, sizeof( PVOID ) );
		}

		if (pLogRecord->Length > OutputBufferLength - batchLength) 
		{
			break;
		}
		RemoveHeadList( &MiniSpyData.OutputBufferList );
		InsertTailList( &batch, &pRecordList->List );
		batchLength += pLogRecord->Length;
		if (++recordsTaken == 64 && batchLength < OutputBufferLength)
		{
			// Keep filling the caller's batch without monopolizing the lock.
			KeReleaseSpinLock( &MiniSpyData.OutputBufferLock, oldIrql );
			KeAcquireSpinLock( &MiniSpyData.OutputBufferLock, &oldIrql );
			if ((ULONG)MiniSpyData.SessionGeneration != Generation)
				break;
			recordsTaken = 0;
		}
	}

	KeReleaseSpinLock( &MiniSpyData.OutputBufferLock, oldIrql );

	//
	//	Protect access to raw user-mode OutputBuffer with an exception handler
	//
	__try
	{
		for (pList = batch.Flink; pList != &batch; pList = pList->Flink) 
		{
			pLogRecord = &CONTAINING_RECORD( pList, RECORD_LIST, List )->LogRecord;
			RtlCopyMemory( OutputBuffer + bytesWritten, pLogRecord, pLogRecord->Length );
			bytesWritten += pLogRecord->Length;
		}
	} 
	__except( EXCEPTION_EXECUTE_HANDLER )
	{
		status = GetExceptionCode();
	}

	if (!NT_SUCCESS( status )) 
	{
		//
		//	Put the whole batch back in front, in order, for the next request.
		//
		KeAcquireSpinLock( &MiniSpyData.OutputBufferLock, &oldIrql );
		if ((ULONG)MiniSpyData.SessionGeneration == Generation && !IsListEmpty( &batch ))
		{
			PLIST_ENTRY head = &MiniSpyData.OutputBufferList;
			batch.Blink->Flink = head->Flink;
			head->Flink->Blink = batch.Blink;
			head->Flink = batch.Flink;
			batch.Flink->Blink = head;
			InitializeListHead( &batch );
		}
		KeReleaseSpinLock( &MiniSpyData.OutputBufferLock, oldIrql );
		bytesWritten = 0;
	}

	while (!IsListEmpty( &batch )) 
	{
		SpyFreeRecord( CONTAINING_RECORD( RemoveHeadList( &batch ), RECORD_LIST, List ) );
	}

	//
	//	Set proper status
	//
	if (NT_SUCCESS( status ) && bytesWritten == 0)
	{
		//
		//	Either nothing is queued, or the next record does not fit.
		//
		status = recordsAvailable ? STATUS_BUFFER_TOO_SMALL : STATUS_NO_MORE_ENTRIES;
	}

	*ReturnOutputBufferLength = bytesWritten;

	return status;
}


/*++

Routine Description:

	This routine frees all the remaining log records in the OutputBufferList
	that are not going to get sent up to the user mode application since
	MiniSpy is shutting down.

	NOTE:  This code must be NON-PAGED because it uses a spin-lock

Arguments:

	None.

Return Value:

	None.

--*/
VOID SpyEmptyOutputBufferList ( VOID )
{
	PLIST_ENTRY pList;
	PRECORD_LIST pRecordList;
	KIRQL oldIrql;
	LIST_ENTRY detached;

	InitializeListHead( &detached );
	KeAcquireSpinLock( &MiniSpyData.OutputBufferLock, &oldIrql );
	MiniSpyData.PendingReadBytes = 0;
	if (!IsListEmpty( &MiniSpyData.OutputBufferList ))
	{
		detached = MiniSpyData.OutputBufferList;
		detached.Flink->Blink = detached.Blink->Flink = &detached;
		InitializeListHead( &MiniSpyData.OutputBufferList );
	}
	KeReleaseSpinLock( &MiniSpyData.OutputBufferLock, oldIrql );
	while (!IsListEmpty( &detached ))
	{
		pList = RemoveHeadList( &detached );
		pRecordList = CONTAINING_RECORD( pList, RECORD_LIST, List );
		SpyFreeRecord( pRecordList );
	}
}

//---------------------------------------------------------------------------
//					  Logging routines
//---------------------------------------------------------------------------

/*++

Routine Description:

	This routine tries to read the MiniSpy-specific parameters from
	the registry.  These values will be found in the registry location
	indicated by the RegistryPath passed in.

	This processes the following registry keys:
	hklm\system\CurrentControlSet\Services\Minispy\MaxRecords
	hklm\system\CurrentControlSet\Services\Minispy\NameQueryMethod


Arguments:

	RegistryPath - the path key which contains the values that are
		the MiniSpy parameters

Return Value:

	None.

--*/
/*
VOID SpyReadDriverParameters ( __in PUNICODE_STRING RegistryPath )
{
	OBJECT_ATTRIBUTES attributes;
	HANDLE driverRegKey;
	NTSTATUS status;
	ULONG resultLength;
	UNICODE_STRING valueName;
	PKEY_VALUE_PARTIAL_INFORMATION pValuePartialInfo;
	UCHAR buffer[sizeof( KEY_VALUE_PARTIAL_INFORMATION ) + sizeof( LONG )];

	//
	//	Open the registry
	//
	InitializeObjectAttributes( &attributes, RegistryPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL );
	status = ZwOpenKey( &driverRegKey, KEY_READ, &attributes );
	if (!NT_SUCCESS( status )) 
	{
		return;
	}

	//
	// Read the MaxRecordsToAllocate entry from the registry
	//
	RtlInitUnicodeString( &valueName, MAX_RECORDS_TO_ALLOCATE );
	status = ZwQueryValueKey( driverRegKey, &valueName, KeyValuePartialInformation, buffer, sizeof(buffer), &resultLength );
	if (NT_SUCCESS( status )) 
	{
		pValuePartialInfo = (PKEY_VALUE_PARTIAL_INFORMATION) buffer;
		ASSERT( pValuePartialInfo->Type == REG_DWORD );
		MiniSpyData.MaxRecordsToAllocate = *((PLONG)&(pValuePartialInfo->Data));
	}

	//
	// Read the NameQueryMethod entry from the registry
	//
	RtlInitUnicodeString( &valueName, NAME_QUERY_METHOD );
	status = ZwQueryValueKey( driverRegKey, &valueName, KeyValuePartialInformation, buffer, sizeof(buffer), &resultLength );

	if (NT_SUCCESS( status )) 
	{
		pValuePartialInfo = (PKEY_VALUE_PARTIAL_INFORMATION) buffer;
		ASSERT( pValuePartialInfo->Type == REG_DWORD );
		MiniSpyData.NameQueryMethod = *((PLONG)&(pValuePartialInfo->Data));
	}

	ZwClose(driverRegKey);
}

*/
