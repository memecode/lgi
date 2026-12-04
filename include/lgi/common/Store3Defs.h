#ifndef _STORE3_DEFS_H_
#define _STORE3_DEFS_H_

//////////////////////////////////////////////////////////////////////////////////////////////////////
// CORE DEFINITIONS (relevant to any implementation)
//////////////////////////////////////////////////////////////////////////////////////////////////////

/// Load state
///
/// This is used by both objects AND iterators
enum Store3State
{
	/// The object is not loaded at all..
    Store3Unloaded,
    /// The object is currently loading (in some worker thread or something)
    /// Best to not try and access anything like data fields.
    Store3Loading,
 	/// The mail object has only it's headers loaded, and not the body.
    Store3Headers,
	/// The object is fully loaded and can be accessed normally.
    Store3Loaded,
};

inline const char *toString(Store3State s)
{
	#define _(s) case s: return #s;
	switch (s)
	{
		_(Store3Unloaded)
		_(Store3Loading)
		_(Store3Headers)
		_(Store3Loaded)
	}
	#undef _
	LAssert(0);
	return "#invalidStore3State";
}

/// Folder system type
enum Store3SystemFolder
{
	Store3SystemNone,
	Store3SystemInbox,
	Store3SystemTrash,
	Store3SystemOutbox,
	Store3SystemSent,
	Store3SystemCalendar,
	Store3SystemContacts,
	Store3SystemSpam,
};

inline const char *toString(Store3SystemFolder s)
{
	#define _(s) case s: return #s;
	switch (s)
	{
		_(Store3SystemNone)
		_(Store3SystemInbox)
		_(Store3SystemTrash)
		_(Store3SystemOutbox)
		_(Store3SystemSent)
		_(Store3SystemCalendar)
		_(Store3SystemContacts)
		_(Store3SystemSpam)
	}
	#undef _
	LAssert(0);
	return "#invalidStore3SystemFolder";
}

/// This defines the possible outcomes of a call or asynchronous operation.
enum Store3Status
{
	// Open mail store specific:
	//--------------------------------------------------------------------------------
	/// The store file is missing
	Store3Missing = -1,
	/// A format upgrade is required to open the store.
	Store3UpgradeRequired = -2,
	/// Function not implemented.
	Store3NotImpl = -3,
	/// Missing permissions for operation.
	Store3NoPermissions = -4,

	// General:
	//--------------------------------------------------------------------------------
	/// An operation was cancelled before it completed.
	Store3Cancelled = -5,
	/// An operation could not complete its full scope; any results are incomplete.
	Store3Partial = -6,
	/// The method failed and no action was taken, or an async operation failed.
	Store3Error = 0,
	/// The method succeeded but the action was not completed immediately, notification
	/// of the actions completion will come later via the callback interface.
	Store3Delayed = 1,
	/// The method succeeded and the action has been already completed.
	Store3Success = 2,
	
};

/// Possible parts of UI
enum Store3UiFields
{
	Store3UiCurrentPos,		// [Set] sets the current progress value
	Store3UiMaxPos,			// [Set] sets the maximum progress value
	Store3UiStatus,			// [Set] set a status/progress string
	Store3UiError,			// [Set] set an error string
	Store3UiInteractive,	// [Get] returns a bool if the user is expecting interaction
	Store3UiCancel,			// [Get] returns a bool indicating if the user has cancelled the operation
	Store3UiNewFormat,		// [Get] returns a integer/enum describing the new format to use
};

enum Store3Backend
{
	Store3Sqlite,
	Store3Imap,
	Store3Mapi,
	Store3Webdav,
};

//////////////////////////////////////////////////////////////////////////////////////////////////////
// MAIL/CALENDAR CLIENT RELATED DEFINITIONS
//////////////////////////////////////////////////////////////////////////////////////////////////////

enum EmailFlags
{
	// Mail flags
	MAIL_SENT = 					(1 << 0),
	MAIL_RECEIVED =					(1 << 1),
	MAIL_CREATED =					(1 << 2),
	MAIL_FORWARDED =				(1 << 3),

	MAIL_REPLIED =					(1 << 4),
	MAIL_ATTACHMENTS =				(1 << 5),
	MAIL_READ = 					(1 << 6),
	// #define MAIL_MARK			(1 << 7),	// Deprecated
	
	MAIL_READY_TO_SEND =			(1 << 8),	// If this flag is set then the user
												// wants to send the mail on the next
												// run. When the user just saves a new
												// message in the outbox this isn't set
												// and isn't sent until they go in and
												// say "send". At which point this flag
												// is set and the message sent
	MAIL_READ_RECEIPT =				(1 << 9),
	MAIL_IGNORE =					(1 << 10),
	MAIL_FIXED_WIDTH_FONT =			(1 << 11),
	
	MAIL_BOUNCED =					(1 << 12),	// The bounce source mail
	MAIL_BOUNCE =					(1 << 13),	// The outgoing copy of a bounced mail
	MAIL_SHOW_IMAGES =				(1 << 14),	// User selected to show images in HTML
	
	MAIL_NEW =	                    (1 << 18),  // Mail is new, cleared after the OnNew event happens
	MAIL_STORED_FLAT =				(1 << 19),  // Message is signed and/or encrypted and needs
												// to be stored in such a way as the RFC822 image
												// is not damaged.

	// Bayesian filter flags:
	MAIL_BAYES_HAM =				(1 << 16),	// Bayesian classified originally as ham
	MAIL_BAYES_SPAM =				(1 << 17),	// Bayesian classified originally as spam
	MAIL_HAM_DB =					(1 << 20),	// In Bayesian ham word database
	MAIL_SPAM_DB =					(1 << 21),	// In Bayesian spam word database
};

extern LString EmailFlagsToStr(int flags);

enum EmailAddressType
{
	MAIL_ADDR_TO = 0,
	MAIL_ADDR_CC = 1,
	MAIL_ADDR_BCC = 2,
	MAIL_ADDR_FROM = 3,
};

enum EmailPriority
{
	// FIELD_PRIORITY is equivilent to the header field: X-Priority
	//	1 - High
	//	...
	//	5 - Low
	MAIL_PRIORITY_HIGH = 1,
	MAIL_PRIORITY_NORMAL = 3,
	MAIL_PRIORITY_LOW = 5,
};

enum CalendarReminderType
{
	CalEmail,
	CalPopup,
	CalScriptCallback,
	CalMaxType,
};

enum CalendarReminderUnits
{
	CalMinutes,
	CalHours,
	CalDays,
	CalWeeks,
	CalMaxUnit,
};

enum CalendarShowTimeAs
{
	CalFree				= 0,
	CalTentative		= 1,
	CalBusy				= 2,
	CalOut				= 3
};

enum CalendarType
{
	CalEvent,
	CalTodo,
	CalJournal,
	CalRequest,
	CalReply,

	CalTypeMax,
};
CalendarType ParseCalendarType(const char *type);
const char *ToString(CalendarType type);

enum CalendarPrivacyType
{
	CalDefaultPriv		= 0,
	CalPublic,
	CalPrivate
};

// To convert to string use 'Store3ItemTypeName'
enum Store3ItemTypes
{
	MAGIC_NONE						= 0x00000000,
	MAGIC_BASE						= 0xAAFF0000,
	MAGIC_MAIL						= (MAGIC_BASE+1),	// Mail item
	MAGIC_CONTACT					= (MAGIC_BASE+2),	// Contact item
	MAGIC_FOLDER_OLD				= (MAGIC_BASE+3),	// Old Store1 folder of items
	MAGIC_MAILBOX					= (MAGIC_BASE+4),	// Root of mail tree (nothing-abstract)
	MAGIC_ATTACHMENT				= (MAGIC_BASE+5),	// Mail attachment
	MAGIC_ANY						= (MAGIC_BASE+6),	// Trash folder type (accepts any object)
	MAGIC_FILTER					= (MAGIC_BASE+7),	// Used to match messages against
	MAGIC_FOLDER					= (MAGIC_BASE+8),	// Folder v2
	MAGIC_CONDITION					= (MAGIC_BASE+9),	// Filter condition
	MAGIC_ACTION					= (MAGIC_BASE+10),	// Filter action
	MAGIC_CALENDAR					= (MAGIC_BASE+11),	// Calendar event
	MAGIC_ATTENDEE					= (MAGIC_BASE+12),	// Event attendee
	MAGIC_GROUP						= (MAGIC_BASE+13),	// Group of contacts
	MAGIC_CALENDAR_FILE				= (MAGIC_BASE+14),	// Calendar attachment
	MAGIC_MAX						= (MAGIC_BASE+15)	// One past the end
};

extern const char *Store3ItemTypeName(Store3ItemTypes t);

// When setting this via LDataI::SetInt the return value is:
// - true if you need to mark the object dirty so that it gets saved
// - false if the flags is stored elsewhere and you don't have to save.
enum Store3Fields
{
	FIELD_NULL = 0,
	FIELD_FLAGS = 1,					// (EmailFlags) The message flags
	FIELD_TO = 2,						// (DIterator<Store3Addr>) List of recipients
	FIELD_CC = 3,						// (EmailAddressType)
	FIELD_FROM = 4,						// (Store3Addr*) The From address
	FIELD_REPLY = 5,					// (Store3Addr*) The Reply-To address
	FIELD_SUBJECT = 6,					// (char*) Subject of the message
	FIELD_TEXT = 7,						// (char*) Textual body
	FIELD_MESSAGE_ID = 8,				// (char*) The message ID
	FIELD_DATE_RECEIVED = 9,			// (LDateTime*) Received date
	FIELD_INTERNET_HEADER = 10,			// (char*) The internet headers

	// Contact fields
	FIELD_FIRST_NAME = 11,				// (char*) First name
	FIELD_LAST_NAME = 12,				// (char*) Last/surname
	FIELD_EMAIL = 13,					// (char*) The default email address
										// \sa 'FIELD_ALT_EMAIL'
	FIELD_HOME_STREET = 14,				// (char*)
	FIELD_HOME_SUBURB = 15,				// (char*)
	FIELD_HOME_POSTCODE = 16,			// (char*)
	FIELD_HOME_STATE = 17,				// (char*)
	FIELD_HOME_COUNTRY = 18,			// (char*)
	FIELD_WORK_PHONE = 19,				// (char*) This was already defined
	FIELD_HOME_PHONE = 20,				// (char*)
	FIELD_HOME_MOBILE = 21,				// (char*)
	FIELD_HOME_IM = 22,					// (char*)
	FIELD_HOME_FAX = 23,				// (char*)
	FIELD_HOME_WEBPAGE = 24,			// (char*)
	FIELD_NICK = 25,					// (char*)
	FIELD_SPOUSE = 26,					// (char*)
	FIELD_NOTE = 27,					// (char*)
	FIELD_PLUGIN_ASSOC = 28,			// (char*)

	// More fields
	FIELD_SIZE = 29,					// (uint64)
	FIELD_DATE_SENT = 30,				// (LDateTime*)
	FIELD_COLUMN = 31,					// (uint64)
	// FIELD_BCC = 32,					// Deprecated
	FIELD_MIME_TYPE = 33,				// (char*) The MIME type
	FIELD_PRIORITY = 34,				// (EmailPriority)
	FIELD_FOLDER_OPEN = 35,				// (bool) True if the folder is expanded to show child folders
	// FIELD_CODE_PAGE = 36,			// Deprecated
	FIELD_COLOUR = 37,					// (uint32) Rgba32
	FIELD_ALTERNATE_HTML = 38,			// (char*) The HTML part of the message
	FIELD_CONTENT_ID = 39,				// (char*) An attachment content ID

	// Filter fields
	FIELD_FILTER_NAME = 40,				// (char*)
	// FIELD_ACT_TYPE = 46,				// Deprecated
	// FIELD_ACT_ARG = 47,				// Deprecated
	// FIELD_DIGEST_INDEX = 48,			// Deprecated
	FIELD_COMBINE_OP = 49,
	FIELD_FILTER_INDEX = 50,
	FIELD_FILTER_SCRIPT = 52,
	FIELD_STOP_FILTERING = 54,
	FIELD_FILTER_INCOMING = 55,
	FIELD_FILTER_OUTGOING = 56,
	FIELD_FILTER_CONDITIONS_XML = 57,
	FIELD_FILTER_ACTIONS_XML = 58,
	FIELD_FILTER_INTERNAL = 59,

	// Calendar fields
	// FIELD_CAL_START_LOCAL = 60,		// **deprecated**
	// FIELD_CAL_END_LOCAL = 61,		// **deprecated**
	FIELD_CAL_SUBJECT = 62,				// (char*) event title
	FIELD_CAL_LOCATION = 63,			// (char*) location of event
	FIELD_CAL_ALL_DAY = 64,				// (bool) All Day setting
	// FIELD_CAL_REMINDER_ACTION = 65,	// **deprecated** (CalendarReminderType) The reminder type
	// FIELD_CAL_REMINDER_UNIT = 66,	// **deprecated** (CalendarReminderUnits) The unit of time
	FIELD_CAL_SHOW_TIME_AS = 67,		// (CalendarShowTimeAs) Busy/Free etc

	FIELD_CAL_RECUR_FREQ = 68,			// (CalRecurFreq) Base time unit of recurring: e.g. Day/Week/Month/Year.
	FIELD_CAL_RECUR_INTERVAL = 69,		// (int) Number of FIELD_CAL_RECUR_FREQ units of time between recurring events.

	FIELD_CAL_RECUR_FILTER_DAYS = 70 ,	// (int) Bitmask of days: Bit 0 = Sunday, Bit 1 = Monday etc
	FIELD_CAL_RECUR_FILTER_MONTHS = 71,	// (int) Bitmask of months: Bit 0 = January, Bit 1 = Feburary etc
	FIELD_CAL_RECUR_FILTER_YEARS = 72,	// (char*) Comma separated list of years to filter on.

	FIELD_CAL_NOTES = 73,				// (char*) Textual notes
	FIELD_CAL_TYPE = 74,				// (CalendarType) The type of event
	FIELD_CAL_COMPLETED = 75,			// (int) 0 -> 100%
	FIELD_CAL_START_UTC = 76,			// (LDateTime*) The start time and date
	FIELD_CAL_END_UTC = 77,				// (LDateTime*) The end time and date

	FIELD_CAL_RECUR_FILTER_POS = 78,	// (char*) Comma separated list of integers defining positions in the month to filter on.
	FIELD_CAL_RECUR_END_DATE = 79,		// (LDateTime*) The end of recurence if FIELD_CAL_RECUR_END_TYPE == CalEndOnDate.
	FIELD_CAL_RECUR_END_COUNT = 80,		// (int) Times to recur if FIELD_CAL_RECUR_END_TYPE == CalEndOnCount.
	FIELD_CAL_RECUR_END_TYPE = 81,		// (CalRecurEndType) Which ending to use... needs an enum
	FIELD_CAL_RECUR = 82,				// (int) true if the event recurs.

	FIELD_CAL_TIMEZONE = 83,			// (char*) The timezone as text in the form <offsetInMinutes>[,<tzIdentifier>]
										// Where offsetInMinutes is numeric and tzIdentifier is textual, usually in the form: Continent/City
	FIELD_CAL_PRIVACY = 84,				// (CalendarPrivacyType) The privacy setting
	FIELD_ATTENDEE_JSON = 85,
	FIELD_CAL_ATTACHMENTS = 86,			// List of attached files

	// 2nd lot of contact fields
	FIELD_WORK_STREET = 90,				// (char*)
	FIELD_WORK_SUBURB = 91,				// (char*)
	FIELD_WORK_POSTCODE = 92,			// (char*)
	FIELD_WORK_STATE = 93,				// (char*)
	FIELD_WORK_COUNTRY = 94,			// (char*)
	// #define FIELD_WORK_PHONE is previously defined
	FIELD_WORK_MOBILE = 95,				// (char*)
	FIELD_WORK_IM = 96,					// (char*)
	FIELD_WORK_FAX = 97,				// (char*)
	FIELD_WORK_WEBPAGE = 98,			// (char*)
	FIELD_COMPANY = 99,					// (char*)

	/* Deprecated
	FIELD_CONTACT_CUST_FLD1 = 100,		// (char*)
	FIELD_CONTACT_CUST_VAL1 = 101,		// (char*)
	FIELD_CONTACT_CUST_FLD2 = 102,		// (char*)
	FIELD_CONTACT_CUST_VAL2 = 103,		// (char*)
	FIELD_CONTACT_CUST_FLD3 = 104,		// (char*)
	FIELD_CONTACT_CUST_VAL3 = 105,		// (char*)
	FIELD_CONTACT_CUST_FLD4 = 106,		// (char*)
	FIELD_CONTACT_CUST_VAL4 = 107,		// (char*)
	*/
	FIELD_CONTACT_IMAGE	= 108,			// (LSurface*)
	FIELD_CONTACT_JSON = 109,			// (char*)

	// Misc additional fields
	FIELD_LABEL = 110,					// (char*) Mail label
	FIELD_CHARSET = 111,				// (char*) A character set
	FIELD_ALT_EMAIL = 112,				// (char*) Comma separated list of alternative,
										// non-default email addresses. The default addr 
										// is stored under 'FIELD_EMAIL'
	FIELD_UID = 113,					// (char*)
	FIELD_TITLE = 114,					// (char*)
	FIELD_TIMEZONE = 115,				// (char*)
	FIELD_REFERENCES = 116,				// (char*)
	FIELD_SERVER_UID = 117,				// (int64) Server identifier
	FIELD_FOLDER_PERM_READ = 118,		// (int64)
	FIELD_FOLDER_PERM_WRITE = 119,		// (int64)
	FIELD_GROUP_NAME = 120,				// (char*) The name of a contact group
	FIELD_HTML_CHARSET = 121,			// (char*) The character set of the HTML body part
	FIELD_POSITION = 122,				// (char*) Role in organisation
	FIELD_GROUP_LIST = 123,				// (char*)
	FIELD_FOLDER_THREAD = 124,			// (int64)
	FIELD_ACCOUNT_ID = 125,				// (int64) The ID of an account
	FIELD_FROM_CONTACT_NAME = 126,		// (char*) Not used at the Store3 level
	FIELD_FWD_MSG_ID = 127,				// (char*) Mail::FwdMsgId

	FIELD_FOLDER_TYPE = 128,			// (Store3ItemTypes)
	FIELD_FOLDER_NAME = 129,			// (char*) Name of the folder
	FIELD_UNREAD = 130,					// (int64) Count of unread items
	FIELD_SORT = 131,					// (int64) Sort setting

	FIELD_STATUS = 132,					// (Store3Status)
	FIELD_VERSION = 133,				// (int64)
	FIELD_ID = 134,						// (int64)
	FIELD_READONLY = 135,				// (bool)
	FIELD_NAME = 136,					// (char*)
	FIELD_WIDTH = 137,					// (int64)
	// #define FIELD_ATTACHMENT_CONTENT	139	- Deprecated
	// #define FIELD_ATTACHMENTS		140 - Deprecated, use FIELD_MIME_SEG instead
	FIELD_CACHE_FILENAME = 141,			// (char*) IMAP backend: the filename
	FIELD_CACHE_FLAGS = 142,			// (char*) IMAP backend: IMAP flags
	FIELD_DONT_SHOW_PREVIEW = 143,		// (bool)
	FIELD_STORE_PASSWORD = 144,			// (char*)
	FIELD_LOADED = 145,					// (Store3State)
	FIELD_DEBUG = 146,					// (char*)
	FIELD_MIME_SEG = 147,				// (LDataIt)
	FIELD_STORE_TYPE = 148,				// (Store3Backend)
	FIELD_BOUNCE_MSG_ID = 149,			// (char*)
	FIELD_FOLDER_INDEX = 150,			// (int64)
	FIELD_FORMAT = 151,					// (int64)
	FIELD_SYSTEM_FOLDER = 152,			// (Store3SystemFolder)
	FIELD_ERROR = 153,					// (char*) An error message
	FIELD_TYPE = 154,					// (char*) The type of the object

	FIELD_ATTACHMENTS_DATA = 155,		// Meta field for specifying attachment data contents
	FIELD_ATTACHMENTS_NAME = 156,		// Meta field for specifying attachment file names
	FIELD_MEMBER_OF_GROUP = 157,		// Meta field for specifying membership of a content group

	FIELD_TEMP_PATH = 158,				// (char*) A temporary path to store files...
	FIELD_HTML_RELATED = 159,			// Array of related attachments for the HTML content.
										// Pass this to an email's SetObj member to add a
										// related attachment.
	FIELD_CAL_REMINDERS = 160,			// Individual reminders as CSV, fields are:
										//		Number, CalendarReminderUnits, CalendarReminderType, Param
										//
										//		CalEmail: param option email address to send to as well as the guests
										//		CalPopup: not used
										//		CalScriptCallback: not impl (but will be the script function and args)
										//
	FIELD_CAL_LAST_CHECK = 161,			// (LDateTime) Ts the calendar event was last checked for reminders
	FIELD_DATE_MODIFIED = 162,			// (LDateTime) Ts of modification
	FIELD_INBOX = 163,					// (LDataFolderI*) Inbox for mail store
	FIELD_OUTBOX = 164,					// (LDataFolderI*) Outbox for mail store
	FIELD_SENT = 165,					// (LDataFolderI*) Sent folder for mail store
	FIELD_TRASH = 166,					// (LDataFolderI*) Trash folder for mail store
	FIELD_IMAP_SEQ = 167,				// (uint32_t) IMAP sequence number
	FIELD_CAL_STATUS = 168,				// (char*) Status of the vCal event.
	FIELD_STORE_STATUS = 169,			// (ScribeAccountletStatusIcon) Status (icon) of a LDataStoreI
	FIELD_RECEIVED_DOMAIN = 170,		// (char*) First "Received:" header domain. (See also SdReceivedDomain)
	FIELD_FOLDER_ITEMS = 171,			// (int64) Number of items in a folder..
	FIELD_PARENT = 172,					// (LDataFolderI*) Parent of store3 item
	FIELD_URI = 173,					// (char*)
	FIELD_FOLDER_PATH = 174,			// (char*)
	FIELD_MAPI_PROFILES = 175,			// (char*) (comma separated?)

	FIELD_MAX,
};

#endif
