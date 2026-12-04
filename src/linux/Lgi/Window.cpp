#include <stdio.h>

#include "lgi/common/Lgi.h"
#include "lgi/common/DragAndDrop.h"
#include "lgi/common/Token.h"
#include "lgi/common/Popup.h"
#include "lgi/common/Panel.h"
#include "lgi/common/Notifications.h"
#include "lgi/common/Menu.h"
#include "lgi/common/EventTargetThread.h"

#include "ViewPriv.h"

using namespace Gtk;
#undef Status
#include "LgiWidget.h"

#define DEBUG_SETFOCUS			0
#define DEBUG_HANDLEVIEWKEY		0
#define DEBUG_POUR				0

#if DEBUG_POUR
#define LOG_POUR(...)			LgiTrace(__VA_ARGS__)
#else
#define LOG_POUR(...)
#endif

extern Gtk::GdkDragAction EffectToDragAction(int Effect);

static LString::Array gtk_context_targets(GdkDragContext *context)
{
	LString::Array fmts;
	if (!context)
		return fmts;

	if (auto targets = gdk_drag_context_list_targets(context))
	{
		for (auto i = targets; i; i = i->next)
		{
			if (auto a = gdk_atom_name((GdkAtom)i->data))
				fmts.Add(a);
			else
				DND_LOG("%s:%i - gdk_atom_name failed.\n", _FL);
		}
	}
	return fmts;
}

///////////////////////////////////////////////////////////////////////
class HookInfo
{
public:
	LWindowHookType Flags;
	LView *Target;
};

enum LAttachState
{
	LUnattached,
	LAttaching,
	LAttached,
	LDetaching,
};

class LWindowPrivate
{
public:
	LPoint Size;
	LKey LastKey = {};
	LArray<HookInfo> Hooks;
	bool SnapToEdge = false;
	LString Icon, gnomeAppType;
	LRect Decor;
	gulong DestroySig = 0;
	LAutoPtr<LSurface> IconImg;
	LAttachState AttachState = LUnattached;
	bool ShowTitleBar = true;
	bool WillFocus = true;
	LPoint lastKnownSize;
	
	// State
	GdkWindowState State = {};
	bool HadCreateEvent = false;
	
	// Focus stuff
	OsView FirstFocus = NULL;
	LViewI *Focus = NULL;
	bool Active = false;

	// Dnd
	LHashTbl<ConstStrKey<char,false>, bool> dndFormats;
	bool dndFormatsDirty = false;

	LWindowPrivate()
	{
		Decor.ZOff(-1, -1);
	}
	
	int GetHookIndex(LView *Target, bool Create = false)
	{
		int i = 0;
		for (auto &h: Hooks)
		{
			if (h.Target == Target)
				return i;
			i++;
		}
		
		if (Create)
		{
			auto &n = Hooks.New();
			n.Target = Target;
			n.Flags = LNoEvents;
			return Hooks.Length() - 1;
		}
		
		return -1;
	}
};

///////////////////////////////////////////////////////////////////////
#define GWND_CREATE		0x0010000

LWindow::LWindow(GtkWidget *w) :
	LView(nullptr)
{
	d = new LWindowPrivate;
	Wnd = GTK_WINDOW(w);
	if (Wnd)
	{
		gtk_window_set_decorated(Wnd, d->ShowTitleBar);
		g_object_set_data(G_OBJECT(Wnd), "LViewI", (LViewI*)this);
	}
	
	_RootAlloc.ZOff(-1, -1);
	_Window = this;
	WndFlags |= GWND_CREATE;
	ClearFlag(WndFlags, GWF_VISIBLE);

    _Lock = new LMutex("LWindow");
}

LWindow::~LWindow()
{
	d->AttachState = LDetaching;
	if (Wnd && d->DestroySig > 0)
	{
		// As we are already in the destructor, we don't want
		// GtkWindowDestroy to try and delete the object again.
		g_signal_handler_disconnect(Wnd, d->DestroySig);
	}

	if (LAppInst &&
		LAppInst->AppWnd == this)
		LAppInst->AppWnd = NULL;

    if (_Root)
	{
		lgi_widget_detach(_Root);
        _Root = NULL;
	}
	
	// This needs to be before the 'gtk_widget_destroy' because that will delete the menu's widgets.
	DeleteObj(Menu);
	
	if (Wnd)
 	{
		gtk_widget_destroy(GTK_WIDGET(Wnd));
		Wnd = NULL;
 	}
 	
	d->AttachState = LUnattached;

	DeleteObj(d);
	DeleteObj(_Lock);
}

int LWindow::WaitThread()
{
	return 0; // Nop for linux
}

bool LWindow::SetIcon(const char *FileName, const char *gnomeAppType)
{
	LString a;
	if (Wnd)
	{
		if (!LFileExists(FileName))
		{
			if (a = LFindFile(FileName))
				FileName = a;
		}

		if (!LFileExists(FileName))
		{
			LgiTrace("%s:%i - SetIcon failed to find '%s'\n", _FL, FileName);
			return false;
		}
		else
		{
			#if defined(LINUX)
			if (gnomeAppType)
				LAppInst->SetApplicationIcon(FileName, gnomeAppType);
			#endif
			
			#if _MSC_VER
				GError *error = NULL;
				if (gtk_window_set_icon_from_file(Wnd, FileName, &error))
					return true;
			#else
				// On windows this is giving a red for blue channel swap error...
				if (d->IconImg.Reset(GdcD->Load(FileName)))
					gtk_window_set_icon(Wnd, d->IconImg->CreatePixBuf());
			#endif
		}
	}
	
	d->Icon = FileName;
	d->gnomeAppType = gnomeAppType;

	return d->Icon != NULL;
}

bool LWindow::GetSnapToEdge()
{
	return d->SnapToEdge;
}

void LWindow::SetSnapToEdge(bool s)
{
	d->SnapToEdge = s;
}

bool LWindow::IsActive()
{
	return d->Active;
}

bool LWindow::SetActive()
{
	if (!Wnd)
		return false;
	gtk_window_present(Wnd);
	return true;
}

bool LWindow::Visible()
{
	return LView::Visible();
}

void LWindow::Visible(bool i)
{
	ThreadCheck();

	auto w = GTK_WIDGET(Wnd);
	if (!w)
		return;

	if (i)
		gtk_widget_show(w);
	else
		gtk_widget_hide(w);
}

bool LWindow::Obscured()
{
	return	d->State == GDK_WINDOW_STATE_WITHDRAWN ||
			d->State == GDK_WINDOW_STATE_ICONIFIED;
}

void LWindow::GtkViewDelete()
{
	delete this;
}

void LWindow::GtkRealize()
{
	d->AttachState = LAttached;
	LView::GtkRealize();
}

void LWindow::GtkDelete()
{
	// Delete everything we own...

	for (unsigned i=0; i<Children.Length(); i++)
	{
		if (auto c = Children[i])
			if (auto v = c->GetLView())
				v->GtkDelete();
	}
	
	// These will be destroyed by GTK after returning from LWindowCallback
	Wnd = nullptr;
	#ifndef __GTK_H__
	_View = nullptr;
	#endif
	
	if (_QuitOnClose)
		LCloseApp();
}

LRect *LWindow::GetDecorSize()
{
	return d->Decor.x2 >= 0 ? &d->Decor : NULL;
}

void LWindow::SetDecor(bool Visible)
{
	if (Wnd)
		gtk_window_set_decorated (Wnd, Visible);
	else
		LgiTrace("%s:%i - No window to set decor.\n", _FL);
}

/*
LViewI *LWindow::WindowFromPoint(int x, int y, bool Debug)
{
	if (!_Root)
		return NULL;

	auto rpos = GtkGetPos(_Root).ZeroTranslate();
	if (!rpos.Overlap(x, y))
		return NULL;

	return LView::WindowFromPoint(x - rpos.x1, y - rpos.y1, Debug);
}
*/

bool LWindow::TranslateMouse(LMouse &m)
{
	m.Target = ViewFromPoint(m);
	if (!m.Target)
		return false;

	LViewI *w = this;
	for (auto p = m.Target; p; p = p->GetParent())
	{
		if (p == w)
		{
			auto ppos = GtkGetPos(GTK_WIDGET(WindowHandle()));
			m.x -= ppos.x1;
			m.y -= ppos.y1;
			break;
		}
		else
		{
			auto pos = p->GetPos();
			m.x -= pos.x1;
			m.y -= pos.y1;
		}
	}

	return true;
}

bool LWindow::GtkDropTarget(LView *view, bool isTarget)
{
	if (!view)
		return false;

	LDragFormats formats(true);
	if (auto target = view->DropTarget())
	{
		target->WillAccept(formats, LPoint(), 0);

		if (formats.Length() == 0)
		{
			printf("%s:%i - WillAccept returned no formats for %s\n",
				_FL, view->GetClass());
				
			return false;
		}
		
		#if 0
		for (auto &fmt: formats.GetAll())
			DND_LOG("%s:%i %s - %s=%s\n", _FL, __func__, view->GetClass(), fmt.Get());
		#endif
	}
	else if (isTarget)
	{
		DND_ERROR("%s:%i - no DropTarget for %s\n",
				_FL, view->GetClass());
		return false;
	}

	for (auto &fmt: formats.GetAll())
	{
		bool has = d->dndFormats.Find(fmt);
		
		// printf("GtkDropTarget for %s, fmt=%s, %i %i\n",
		// 	view->GetClass(), fmt.Get(), has, isTarget);
		
		if (isTarget ^ has)
		{
			if (isTarget)
				d->dndFormats.Add(fmt, true);
			else
				d->dndFormats.Delete(fmt);
			
			if (!d->dndFormatsDirty)
			{
				d->dndFormatsDirty = true;
				PostEvent(M_DND_UPDATE_FORMATS); // ok if this fails..
				// it's probably because the window isn't mapped yet, in
				// which case we'll update in the OnCreate event...
			}
		}
	}
	
	return true;
}

gboolean LWindow::GtkEvent(GtkWidget *widget, GdkEvent *event)
{
	if (!event)
	{
		printf("%s:%i - No event.\n", _FL);
		return FALSE;
	}

	#if 0
	if (event->type != 28)
		LgiTrace("%s::GtkEvent(%i) name=%s\n", GetClass(), event->type, Name());
	#endif
	switch (event->type)
	{
		case GDK_DELETE:
		{
			bool Close = OnRequestClose(false);
			if (Close)
			{
				// This last known size is used by SerializeState
				gint sx = 0, sy = 0;
				gtk_window_get_size(Wnd, &sx, &sy);
				if (sx && sy)
					d->lastKnownSize = LPoint(sx, sy);
				
				GtkDelete();
			}
			return !Close;
		}
		case GDK_DESTROY:
		{
			delete this;
			return true;
		}
		case GDK_KEY_PRESS:
		case GDK_KEY_RELEASE:
		{
			auto ModFlags = LAppInst->GetKeyModFlags();
			auto e = &event->key;
			#define KEY(name) GDK_KEY_##name

			LKey k;
			k.Down(e->type == GDK_KEY_PRESS);
			k.c16 = k.vkey = e->keyval;
			k.Shift((e->state & ModFlags->Shift) != 0);
			k.Ctrl((e->state & ModFlags->Ctrl) != 0);
			k.Alt((e->state & ModFlags->Alt) != 0);
			k.System((e->state & ModFlags->System) != 0);
			
			#if 0//def _DEBUG
			if (k.vkey == GDK_KEY_Meta_L ||
				k.vkey == GDK_KEY_Meta_R)
				break;
			#endif
			
			k.IsChar = !k.Ctrl() &&
						!k.Alt() &&
						!k.System() &&
						(k.c16 >= ' ') &&
						(k.c16 >> 8 != 0xff);
			if (e->keyval > 0xff && e->string != NULL)
			{
				// Convert string to unicode char
				auto *i = e->string;
				ptrdiff_t len = strlen(i);
				k.c16 = LgiUtf8To32((uint8_t *&) i, len);
			}
		
			switch (k.vkey)
			{
				case GDK_KEY_ISO_Left_Tab:
				case KEY(Tab):
					k.IsChar = true;
					k.c16 = k.vkey = LK_TAB;
					break;
				case KEY(Return):
				case KEY(KP_Enter):
					k.IsChar = true;
					k.c16 = k.vkey = LK_RETURN;
					break;
				case GDK_KEY_BackSpace:
					k.c16 = k.vkey = LK_BACKSPACE;
					k.IsChar = !k.Ctrl() && !k.Alt() && !k.System();
					break;
				case KEY(Left):
					k.vkey = k.c16 = LK_LEFT;
					break;
				case KEY(Right):
					k.vkey = k.c16 = LK_RIGHT;
					break;
				case KEY(Up):
					k.vkey = k.c16 = LK_UP;
					break;
				case KEY(Down):
					k.vkey = k.c16 = LK_DOWN;
					break;
				case KEY(Page_Up):
					k.vkey = k.c16 = LK_PAGEUP;
					break;
				case KEY(Page_Down):
					k.vkey = k.c16 = LK_PAGEDOWN;
					break;
				case KEY(Home):
					k.vkey = k.c16 = LK_HOME;
					break;
				case KEY(End):
					k.vkey = k.c16 = LK_END;
					break;
				case KEY(Delete):
					k.vkey = k.c16 = LK_DELETE;
					break;
			
				#define KeyPadMap(gdksym, ch, is) \
					case gdksym: k.c16 = ch; k.IsChar = is; break;
			
				KeyPadMap(KEY(KP_0), '0', true)
				KeyPadMap(KEY(KP_1), '1', true)
				KeyPadMap(KEY(KP_2), '2', true)
				KeyPadMap(KEY(KP_3), '3', true)
				KeyPadMap(KEY(KP_4), '4', true)
				KeyPadMap(KEY(KP_5), '5', true)
				KeyPadMap(KEY(KP_6), '6', true)
				KeyPadMap(KEY(KP_7), '7', true)
				KeyPadMap(KEY(KP_8), '8', true)
				KeyPadMap(KEY(KP_9), '9', true)

				KeyPadMap(KEY(KP_Space), ' ', true)
				KeyPadMap(KEY(KP_Tab), '\t', true)
				KeyPadMap(KEY(KP_F1), LK_F1, false)
				KeyPadMap(KEY(KP_F2), LK_F2, false)
				KeyPadMap(KEY(KP_F3), LK_F3, false)
				KeyPadMap(KEY(KP_F4), LK_F4, false)
				KeyPadMap(KEY(KP_Home), LK_HOME, false)
				KeyPadMap(KEY(KP_Left), LK_LEFT, false)
				KeyPadMap(KEY(KP_Up), LK_UP, false)
				KeyPadMap(KEY(KP_Right), LK_RIGHT, false)
				KeyPadMap(KEY(KP_Down), LK_DOWN, false)
				KeyPadMap(KEY(KP_Page_Up), LK_PAGEUP, false)
				KeyPadMap(KEY(KP_Page_Down), LK_PAGEDOWN, false)
				KeyPadMap(KEY(KP_End), LK_END, false)
				KeyPadMap(KEY(KP_Begin), LK_HOME, false)
				KeyPadMap(KEY(KP_Insert), LK_INSERT, false)
				KeyPadMap(KEY(KP_Delete), LK_DELETE, false)
				KeyPadMap(KEY(KP_Equal), '=', true)
				KeyPadMap(KEY(KP_Multiply), '*', true)
				KeyPadMap(KEY(KP_Add), '+', true)
				KeyPadMap(KEY(KP_Separator), '|', true) // is this right?
				KeyPadMap(KEY(KP_Subtract), '-', true)
				KeyPadMap(KEY(KP_Decimal), '.', true)
				KeyPadMap(KEY(KP_Divide), '/', true)
			}
		
			if (ModFlags->Debug)
			{
				::	LString Msg;
				Msg.Printf("e->state=%x %s", e->state, ModFlags->FlagsToString(e->state).Get());
				k.Trace(Msg);
			}

			auto v = d->Focus ? d->Focus : this;
			if (!HandleViewKey(v->GetLView(), k))
			{
				if (!k.Down())
					return false;

				if (k.vkey == LK_TAB || k.vkey == KEY(ISO_Left_Tab))
				{
					// Do tab between controls
					LArray<LViewI*> a;
					BuildTabStops(this, a);
					int idx = a.IndexOf((LViewI*)v);
					if (idx >= 0)
					{
						idx += k.Shift() ? -1 : 1;
						int next_idx = idx == 0 ? a.Length() -1 : idx % a.Length();                    
						LViewI *next = a[next_idx];
						if (next)
						{
							// LgiTrace("Setting focus to %i of %i: %s, %s, %i\n", next_idx, a.Length(), next->GetClass(), next->GetPos().GetStr(), next->GetId());
							next->Focus(true);
						}
					}
				}
				else if (k.System())
				{
					if (ToLower(k.c16) == 'q')
					{
						auto AppWnd = LAppInst->AppWnd;
						auto Wnd = AppWnd ? AppWnd : this;
						if (Wnd->OnRequestClose(false))
						{
							Wnd->Quit();
							return true;
						}
					}
				}
				else return false;
			}
			break;
		}
		case GDK_CONFIGURE:
		{
			GdkEventConfigure *c = &event->configure;
			gint width = 0, height = 0;
			gtk_window_get_size(Wnd, &width, &height);
			Pos.Set(c->x, c->y, c->x+width-1, c->y+height-1);
			// printf("%s::GDK_CONFIGURE size=%s\n", GetClass(), Pos.GetStr());
			OnPosChange();
			return FALSE;
			break;
		}
		case GDK_FOCUS_CHANGE:
		{
			d->Active = event->focus_change.in;
			#if 0
			printf("%s/%s::GDK_FOCUS_CHANGE(%i)\n",
				GetClass(),
				Name(),
				event->focus_change.in);
			#endif
			break;
		}
		case GDK_WINDOW_STATE:
		{
			d->State = event->window_state.new_window_state;
			break;
		}
		case GDK_PROPERTY_NOTIFY:
		{
  			gchar *Name = gdk_atom_name (event->property.atom);
  			if (!Name)
  				break;
  			if (!_stricmp(Name, "_NET_FRAME_EXTENTS"))
  			{
	  			// printf("PropChange: %i - %s\n", event->property.atom, Name);
	  			unsigned long *extents = NULL;
				if (gdk_property_get(event->property.window,
									gdk_atom_intern ("_NET_FRAME_EXTENTS", FALSE),
									gdk_atom_intern ("CARDINAL", FALSE),
									0,
									sizeof (unsigned long) * 4,
									FALSE,
									NULL,
									NULL,
									NULL,
									(guchar **)&extents))
				{
					d->Decor.Set(extents[0], extents[2], extents[1], extents[3]);					
					g_free(extents);
				}
				else printf("%s:%i - Error: gdk_property_get failed.\n", _FL);
	  		}  	
	  		
	  		g_free(Name);		
			break;
		}
		case GDK_UNMAP:
		{
			// LgiTrace("%s:%i - Unmap %s\n", _FL, GetClass());
			break;
		}
		case GDK_VISIBILITY_NOTIFY:
		{
			// LgiTrace("%s:%i - Visible %s\n", _FL, GetClass());
			break;
		}
		case GDK_DRAG_ENTER:
		{
			LgiTrace("%s:%i - GDK_DRAG_ENTER\n", _FL);
			break;
		}
		case GDK_DRAG_LEAVE:
		{
			LgiTrace("%s:%i - GDK_DRAG_LEAVE\n", _FL);
			break;
		}
		case GDK_DRAG_MOTION:
		{
			LgiTrace("%s:%i - GDK_DRAG_MOTION\n", _FL);
			break;
		}
		case GDK_DRAG_STATUS:
		{
			LgiTrace("%s:%i - GDK_DRAG_STATUS\n", _FL);
			break;
		}
		case GDK_DROP_START:
		{
			LgiTrace("%s:%i - GDK_DROP_START\n", _FL);
			break;
		}
		case GDK_DROP_FINISHED:
		{
			LgiTrace("%s:%i - GDK_DROP_FINISHED\n", _FL);
			break;
		}
		default:
		{
			printf("%s:%i - Unknown event %i\n", _FL, event->type);
			return false;
		}
	}
	
	return true;
}

static
gboolean
GtkWindowDestroy(GtkWidget *widget, LWindow *This)
{
	delete This;
	return true;
}

static
void
GtkWindowRealize(GtkWidget *widget, LWindow *This)
{
	#if 0
	LgiTrace("GtkWindowRealize, This=%p(%s\"%s\")\n",
		This, (NativeInt)This > 0x1000 ? This->GetClass() : 0, (NativeInt)This > 0x1000 ? This->Name() : 0);
	#endif

	This->GtkRealize();
}

void
GtkRootResize(GtkWidget *widget, GdkRectangle *r, LView *This)
{
	if (auto w = This->GetWindow())
	{
		if (r)
		{
			w->_RootAlloc = *r;
			#ifdef _DEBUG
			// printf("%s got root alloc: %s\n", w->GetClass(), w->_RootAlloc.GetStr());
			#endif
		}
		else LgiTrace("%s:%i - no alloc rect param?\n", _FL);
		
		w->PourAll();
	}
}

void
LWindowUnrealize(GtkWidget *widget, LWindow *wnd)
{
	// printf("%s:%i - LWindowUnrealize %s\n", _FL, wnd->GetClass());
}

bool DndPointMap(LViewI *&view, LPoint &localPt, LDragDropTarget *&t, LWindow *Wnd, LPoint mousePt, int param = 0)
{
	LRect cli = Wnd->GetClient(false);

	t = nullptr;
	view = Wnd->ViewFromPoint(mousePt - cli.TopLeft(), &localPt, param);
	if (!view)
	{
		// DND_ERROR("%s:%i - <no view> @ %s\n", _FL, mousePt.GetStr().Get());
		return false;
	}

	/*
	v->WindowVirtualOffset(&p);
	p.x = pt.x - p.x;
	p.y = pt.y - p.y;
	*/

	for (LViewI *v = view; !t && v; v = v->GetParent())
		t = v->DropTarget();
	if (t)
		return true;

	/*
	static uint64_t lastTs = 0;
	auto now = LCurrentTime();
	if (now - lastTs > 2000)
	{
		lastTs = now;
		DND_ERROR("%s:%i - No target for %s @ %s\n", _FL, view->GetClass(), mousePt.GetStr().Get());
		for (LViewI *v = view; !t && v; v = v->GetParent())
			DND_ERROR("	view=%s\n", view->GetClass());
	}
	*/
	return false;
}

void
LWindowDragBegin(GtkWidget *widget, GdkDragContext *context, LWindow *Wnd)
{
	auto fmts = gtk_context_targets(context);
	DND_LOG("%s:%i - %s %s, targets=%s\n", _FL, Wnd->GetClass(), __func__, LString(",").Join(fmts).Get());
}

void
LWindowDragDataDelete(GtkWidget *widget, GdkDragContext *context, LWindow *Wnd)
{
	auto fmts = gtk_context_targets(context);
	DND_LOG("%s:%i - %s %s, targets=%s\n", _FL, Wnd->GetClass(), __func__, LString(",").Join(fmts).Get());
}

void
LWindowDragDataGet(GtkWidget *widget, GdkDragContext *context, GtkSelectionData *sel, guint info, guint time, LWindow *Wnd)
{
	auto dropSrc = (LDragDropSource*)g_object_get_data(G_OBJECT(widget), "DragDropSource");

	// GTK calls this once per requested format; get the specific format being asked for.
	auto requestedFmt = gdk_atom_name(gtk_selection_data_get_target(sel));

	DND_LOG("%s:%i - %s %s, dropSrc=%p, requested=%s\n",
		_FL,
		Wnd->GetClass(), __func__,
		dropSrc,
		requestedFmt);

	if (!dropSrc || !requestedFmt)
	{
		DND_ERROR("%s:%i - missing param: %p,%p\n", _FL, dropSrc, requestedFmt);
		return;
	}

	LArray<LDragData> dragData;
	dragData.New().Format = requestedFmt;

	if (!dropSrc->GetData(dragData) ||
		dragData.Length() == 0 ||
		dragData[0].Data.Length() == 0)
	{
		DND_ERROR("%s:%i - GetData failed for '%s'\n", _FL, requestedFmt);
		return;
	}

	LVariant &v = dragData[0].Data[0];
	auto type_atom = gdk_atom_intern(requestedFmt, false);
	switch (v.Type)
	{
		case GV_STRING:
		{
			auto s = v.Str();
			if (s)
				gtk_selection_data_set(sel, type_atom, 8, (Gtk::guchar*)s, strlen(s) + 1);
			break;
		}
		case GV_BINARY:
		{
			if (v.Value.Binary.Data)
				gtk_selection_data_set(sel, type_atom, 8, (Gtk::guchar*)v.Value.Binary.Data, v.Value.Binary.Length);
			break;
		}
		default:
			DND_ERROR("%s:%i - unhandled data type %i for '%s'\n", _FL, v.Type, requestedFmt);
			break;
	}
}

void
LWindowDragDataReceived(GtkWidget *widget, GdkDragContext *context, gint x, gint y, GtkSelectionData *data, guint info, guint time, LWindow *Wnd)
{
	LPoint p, mousePt(x, y);
	LViewI *v = nullptr;
	LDragDropTarget *t = nullptr;
	auto wView = LWidgetToView(widget);
	
	printf("%s:%i - LWindowDragDataReceived wid=%p/%s wnd=%s type=%s\n",
		_FL, wView, wView?wView->GetClass():nullptr, Wnd?Wnd->GetClass():nullptr,
		widget?g_type_name(G_TYPE_FROM_INSTANCE(widget)):"null");
	
	if (!DndPointMap(v, p, t, Wnd, mousePt))
	{
		LgiTrace("%s:%i - DndPointMap false.\n", _FL);
		return;
	}
	
	auto type = gdk_atom_name(gtk_selection_data_get_data_type(data));
	LDragData *dropData = nullptr;
	for (auto &d: t->Data)
	{
		if (d.Format.Equals(type))
		{
			dropData = &d;
			break;
		}
	}

	if (!dropData)
	{
		// Create a data for this drop:
		if (dropData = &t->Data.New())
			dropData->Format = type;
	}

	if (!dropData)
	{
		DND_ERROR("%s:%i - no dropData.\n", _FL);
	}

	gint length = 0;
	if (auto ptr = gtk_selection_data_get_data_with_length(data, &length))
	{
		LgiTrace("%s:%i - LWindowDragDataReceived got data '%s', bytes=%i\n",
				_FL, type, (int)length);
		dropData->Data[0].SetBinary(length, (void*)ptr, false);

		DND_LOG("%s:%i - t=%p t->Data.len=%i\n", _FL, t, (int)t->Data.Length());
		Wnd->PostEvent(M_DND_DATA_RECEIVED);
	}
	else
	{
		LgiTrace("%s:%i - LWindowDragDataReceived: gtk_selection_data_get_data_with_length failed for '%s'.\n", _FL, type);
	}
}

int GetAcceptFmts(LString::Array &Formats, GdkDragContext *context, LViewI *v, LDragDropTarget *t, LPoint &p, int debugLog = false)
{
	int KeyState = 0;
	LDragFormats formats(true);

	// Load all the formats from 'context' into 'formats'
	for (auto a: gtk_context_targets(context))
		formats.Supports(a);
		
	// Now switch it to target mode, and ask 't' to fill out what it supports:
	formats.SetSource(false);
	if (debugLog)
		DND_LOG("%s:%i %s - all fmts: %s\n", _FL, __func__, LString(",").Join(formats.GetAll()).Get());

	auto Flags = t->WillAccept(formats, p, KeyState);
	auto sup = formats.GetSupported();
	if (sup.Length())
	{
		if (debugLog)
			DND_LOG("%s:%i %s - supported fmts: %s\n", _FL, __func__, LString(",").Join(formats.GetSupported()).Get());
		Formats += sup;
	}
	else
	{
		/*
		DND_ERROR("%s:%i - %s no supported formats in '%s'\n",
			_FL, t->GetClass(), formats.ToString().Get());
		*/
	}
	
	return Flags;
}

struct LGtkDrop : public LView::ViewEventTarget
{
	uint64_t Start = 0;
	LPoint p;
	LViewI *v = nullptr;
	LDragDropTarget *t = nullptr;
	LWindow *wnd = nullptr;
	GdkDragContext *context = nullptr;
	guint time = 0;

	LArray<LDragData> Data;
	int KeyState = 0;
	int Flags = 0;
	
	const char *GetClass() { return "LGtkDrop"; }
	
	LGtkDrop(GtkWidget *widget,
			 GdkDragContext *Context,
			 LPoint mousePt,
			 guint Time,
			 LWindow *Wnd)
		: LView::ViewEventTarget(Wnd, M_DND_DATA_RECEIVED)
		, wnd(Wnd)
		, context(Context)
		, time(Time)
	{
		Start = LCurrentTime();
		
		// Map the point to a view...
		if (!DndPointMap(v, p, t, Wnd, mousePt))
		{
			DND_ERROR("%s:%i - DndPointMap failed in LGtkDrop!\n", _FL);
			return;
		}
			
		DND_LOG("%s:%i - LGtkDrop created, v=%p/%s\n", _FL, v, v?v->GetClass():nullptr);

		t->Data.Length(0);
		
		// Request the data...
		if (t->acceptedFormats.Length() == 0)
		{
			DND_ERROR("%s:%i - no accept formats!\n", _FL);
			PostEvent(M_DND_DATA_RECEIVED);
		}
		else
		{
			auto hnd = GTK_WIDGET(Wnd->WindowHandle());
		
			for (auto f: t->acceptedFormats)
				t->Data.New().Format = f;

			// Start the first one... sigh. If only you know, we could do them all in one go?!
			DND_LOG("%s:%i gtk_drag_get_data: %s\n", _FL, t->acceptedFormats[0].Get());
			gtk_drag_get_data(hnd, context, gdk_atom_intern(t->acceptedFormats[0], true), time);
		}
		
		DND_LOG("%s:%i - t->Data formats=%i target=%p\n", _FL, (int)t->Data.Length(), t);
		
		// Callbacks should be received by LWindowDragDataReceived
		// Once they have all arrived or the timeout has been reached we call OnComplete
		Wnd->SetPulse(500);
	}
	
	~LGtkDrop()
	{
		DND_LOG("%s:%i - LGtkDrop deleted.\n", _FL);
	}
	
	LMessage::Result OnEvent(LMessage *Msg)
	{
		switch (Msg->Msg())
		{
			case M_DND_DATA_RECEIVED:
			{
				size_t HasData = 0;
				const char *firstEmpty = nullptr;
				for (auto &d: t->Data)
				{
					if (d.Data.Length() > 0)
						HasData++;
					else if (!firstEmpty)
						firstEmpty = d.Format;
				}

				DND_LOG("%s:%i - Got M_DND_DATA_RECEIVED %i of %i, firstEmpty=%p\n",
					_FL, (int)HasData, (int)t->Data.Length(), firstEmpty);
					
				if (HasData >= t->Data.Length())
				{
					OnComplete(false);
					return OBJ_DELETED;
				}
				else if (firstEmpty)
				{
					// Request the next format:
					auto hnd = GTK_WIDGET(wnd->WindowHandle());
					DND_LOG("%s:%i gtk_drag_get_data: %s\n", _FL, firstEmpty);
					gtk_drag_get_data(hnd, context, gdk_atom_intern(firstEmpty, true), time);
				}
				else
				{
					DND_ERROR("%s:%i - no empty data slot?\n", _FL);
				}
				break;
			}
		}
		return 0;
	}
	
	void OnPulse()
	{
		auto now = LCurrentTime();
		DND_LOG("%s:%i - LGtkDrop::OnPulse %i\n", _FL, (int)(now - Start));
		if (now - Start >= 3000)
		{
			OnComplete(true);
		}
	}
	
	void OnComplete(bool isTimeout)
	{
		DND_LOG("%s:%i - OnComplete(%i)\n", _FL, isTimeout);
		t->OnDrop(t->Data, p, KeyState);
		wnd->GtkDropInProgress(false);
		t->OnDragExit();
		delete this;
	}
};

gboolean
LWindowDragDataDrop(GtkWidget *widget, GdkDragContext *context, gint x, gint y, guint time, LWindow *Wnd)
{
	LPoint mousePt(x, y);
	Wnd->GtkDropInProgress(true);
	auto obj = new LGtkDrop(widget, context, mousePt, time, Wnd);
	DND_LOG("%s:%i - LWindowDragDataDrop LGtkDrop: %p\n", _FL, obj);
	return obj != NULL;
}

void
LWindowDragEnd(GtkWidget *widget, GdkDragContext *context, LWindow *Wnd)
{
	DND_LOG("%s:%i - LWindowDragEnd (cls=%s, hnds=%i)\n", _FL, Wnd->GetClass(), (int)LDragDropTarget::Handles.Length());

	// Clear the active drag source stored at drag-begin time.
	g_object_set_data(G_OBJECT(widget), "DragDropSource", nullptr);

	for (auto hnd: LDragDropTarget::Handles)
		PostThreadEvent(hnd, M_DND_END);
		
	LDragDropTarget::Handles.Empty();
}

gboolean
LWindowDragFailed(GtkWidget *widget, GdkDragContext *context, GtkDragResult result, LWindow *Wnd)
{
	if (auto targetLst = gtk_drag_dest_get_target_list(widget))
	{
		gint n_targets = 0;
		if (auto targets = gtk_target_table_new_from_list(targetLst, &n_targets))
		{
			DND_LOG("%s:%i - LWindowDragFailed window=%s supports:\n", _FL, Wnd->GetClass());
			for (int i=0; i<n_targets; i++)
				DND_LOG("    target=%s\n", targets[i].target);
			gtk_target_table_free(targets, n_targets);
		}
	}
	else DND_ERROR("%s:%i - no targets on window.\n", _FL);

	DND_LOG("%s:%i - LWindowDragFailed cls=%s result=%i context.targets=%s\n",
		_FL,
		Wnd->GetClass(),
		result,
		LString(",").Join(gtk_context_targets(context)).Get());
		
	return false;
}

void
LWindowDragLeave(GtkWidget *widget, GdkDragContext *context, guint time, LWindow *Wnd)
{
	DND_LOG("%s:%i - LWindowDragLeave cls=%s\n", _FL, Wnd->GetClass());
	if (Wnd->curDndViewHnd)
	{
		PostThreadEvent(Wnd->curDndViewHnd, M_DND_EXIT);
		Wnd->curDndViewHnd = 0;
	}
}

gboolean
LWindowDragMotion(GtkWidget *widget, GdkDragContext *context, gint x, gint y, guint time, LWindow *Wnd)
{
	static LString::Array contextFmts, acceptedFmts;
	static int prevFlags = 0;

	LPoint p, mousePt(x, y);
	LViewI *v = nullptr;
	LDragDropTarget *t = nullptr;

	if (!DndPointMap(v, p, t, Wnd, mousePt))
	{
		if (Wnd->curDndViewHnd)
			PostThreadEvent(Wnd->curDndViewHnd, M_DND_EXIT);
		Wnd->curDndViewHnd = 0;

		// DND_ERROR("%s:%i - DndPointMap failed\n", _FL);
		return false;
	}

	// Store a handle to the view in LDragDropTarget. When it comes time
	// for the 'end' event use that to call each target's OnDragExit method.
	auto hnd = v->AddDispatch();
	if (LDragDropTarget::Handles.IndexOf(hnd) < 0)
		LDragDropTarget::Handles.Add(hnd);

	if (hnd != Wnd->curDndViewHnd)
	{
		if (Wnd->curDndViewHnd)
			PostThreadEvent(Wnd->curDndViewHnd, M_DND_EXIT);
		Wnd->curDndViewHnd = hnd;
		if (Wnd->curDndViewHnd)
			PostThreadEvent(Wnd->curDndViewHnd, M_DND_ENTER);
	}

	t->acceptedFormats.Empty();
	int Flags = GetAcceptFmts(t->acceptedFormats, context, v, t, p);

	bool changed = false;
	auto contextFormats = gtk_context_targets(context);
	if (contextFormats != contextFmts)
	{
		changed = true;
		contextFmts = contextFormats;
	}
	if (t->acceptedFormats != acceptedFmts)
	{
		changed = true;
		acceptedFmts = t->acceptedFormats;
	}
	if (prevFlags != Flags)
	{
		changed = true;
		prevFlags = Flags;
	}

	gdk_drag_status(context, EffectToDragAction(Flags), time);

	#if 1
		if (changed)
			DND_LOG("%s:%i - LWindowDragMotion=%i v=%s context=%s accepted=%s\n",
				_FL, Flags, v->GetClass(),
				LString(",").Join(contextFmts).Get(),
				LString(",").Join(acceptedFmts).Get());
	#endif
		
	return Flags != DROPEFFECT_NONE;
}

bool LWindow::Attach(LViewI *p)
{
	bool Status = false;

	ThreadCheck();
	
	// Setup default button...
	if (!_Default)
		_Default = FindControl(IDOK);

	// Create a window if needed..
	if (!Wnd)
		Wnd = GTK_WINDOW(gtk_window_new(GTK_WINDOW_TOPLEVEL));

	if (Wnd)
	{
		SetTitleBar(d->ShowTitleBar);
		SetWillFocus(d->WillFocus);
	
		auto Widget = GTK_WIDGET(Wnd);
		LView *i = this;
		if (Pos.X() > 0 && Pos.Y() > 0)
			gtk_window_resize(Wnd, Pos.X(), Pos.Y());
		
		auto Obj = G_OBJECT(Wnd);
		g_object_set_data(Obj, "LViewI", (LViewI*)this);

		d->DestroySig = g_signal_connect(Obj, "destroy", G_CALLBACK(GtkWindowDestroy), this);
		g_signal_connect(Obj, "delete_event",			G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "key-press-event",		G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "key-release-event",		G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "focus-in-event",			G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "focus-out-event",		G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "window-state-event",		G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "property-notify-event",	G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "configure-event",		G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "unmap-event",			G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "visibility-notify-event",G_CALLBACK(GtkViewCallback), i);

		g_signal_connect(Obj, "realize",				G_CALLBACK(GtkWindowRealize), i);
		g_signal_connect(Obj, "unrealize",				G_CALLBACK(LWindowUnrealize), i);

		g_signal_connect(Obj, "drag-begin",				G_CALLBACK(LWindowDragBegin), i);
		g_signal_connect(Obj, "drag-data-delete",		G_CALLBACK(LWindowDragDataDelete), i);
		g_signal_connect(Obj, "drag-data-received",		G_CALLBACK(LWindowDragDataReceived), i);
		g_signal_connect(Obj, "drag-drop",				G_CALLBACK(LWindowDragDataDrop), i);
		g_signal_connect(Obj, "drag-failed",			G_CALLBACK(LWindowDragFailed), i);
		g_signal_connect(Obj, "drag-leave",				G_CALLBACK(LWindowDragLeave), i);
		g_signal_connect(Obj, "drag-motion",			G_CALLBACK(LWindowDragMotion), i);

		// These are implemented by 'LDragDropSource::Drag' with the specific source that has
		// the data:
		g_signal_connect(Obj, "drag-data-get",			G_CALLBACK(LWindowDragDataGet), i);
		//		g_signal_connect(Obj, "drag-end",				G_CALLBACK(LWindowDragEnd), i);

		#if 0
		g_signal_connect(Obj, "button-press-event",		G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "button-release-event",	G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "motion-notify-event",	G_CALLBACK(GtkViewCallback), i);
		g_signal_connect(Obj, "scroll-event",			G_CALLBACK(GtkViewCallback), i);
		#endif

		gtk_widget_add_events(	Widget,
								GDK_KEY_PRESS_MASK |
								GDK_KEY_RELEASE_MASK |
								GDK_FOCUS_CHANGE_MASK |
								GDK_STRUCTURE_MASK |
								GDK_VISIBILITY_NOTIFY_MASK);
		gtk_window_set_title(Wnd, LBase::Name());
		d->AttachState = LAttaching;

		// g_action_map_add_action_entries (G_ACTION_MAP(Wnd), app_entries, G_N_ELEMENTS (app_entries), Wnd);

		// This call sets up the GdkWindow handle
		_Root = lgi_widget_new(this, true);
		
		gtk_widget_realize(Widget);
		gtk_window_move(Wnd, Pos.x1, Pos.y1);		

		if (_Root)
        {
			g_signal_connect(_Root, "size-allocate",	G_CALLBACK(GtkRootResize), i);

			auto container = GTK_CONTAINER(Wnd);
			LAssert(container != NULL);
			if (!gtk_widget_get_parent(_Root))
				gtk_container_add(container, _Root);
            gtk_widget_show(_Root);
        }

		// Do a rough layout of child windows
		PourAll();

		// Add icon
		if (d->Icon)
		{
			SetIcon(d->Icon, d->gnomeAppType);
			d->Icon.Empty();
		}

		auto p = GetParent();
		if (p)
		{
			auto pHnd = p->WindowHandle();
			if (!pHnd)
				LgiTrace("%s:%i - SetParent() - no pHnd from %s.\n", _FL, p->GetClass());
			else
				gtk_window_set_transient_for(GTK_WINDOW(Wnd), pHnd);
		}
		
		Status = true;
	}
	
	return Status;
}

bool LWindow::OnRequestClose(bool OsShuttingDown)
{
	if (GetQuitOnClose())
	{
		LCloseApp();
	}

	return LView::OnRequestClose(OsShuttingDown);
}

bool LWindow::HandleViewMouse(LView *v, LMouse &m)
{
	if (m.Down() && !m.IsMove())
	{
		bool InPopup = false;
		for (LViewI *p = v; p; p = p->GetParent())
		{
			if (dynamic_cast<LPopup*>(p))
			{
				InPopup = true;
				break;
			}
		}
		if (!InPopup && LPopup::CurrentPopups.Length())
		{
			for (int i=0; i<LPopup::CurrentPopups.Length(); i++)
			{
				LPopup *p = LPopup::CurrentPopups[i];
				if (p->Visible())
					p->Visible(false);
			}
		}
	}

	for (int i=0; i<d->Hooks.Length(); i++)
	{
		if (d->Hooks[i].Flags & LMouseEvents)
		{
			if (!d->Hooks[i].Target->OnViewMouse(v, m))
			{
				return false;
			}
		}
	}
	
	return true;
}

bool LWindow::HandleViewKey(LView *v, LKey &k)
{
	bool Status = false;
	LViewI *Ctrl = 0;
	
	#if DEBUG_HANDLEVIEWKEY
	bool Debug = k.vkey != LK_LSHIFT && k.vkey != LK_LCTRL;
	char SafePrint = k.c16 < ' ' ? ' ' : k.c16;
	
	// if (Debug)
	{
		auto keyName = LKey::KeyName(k.vkey);
		auto keyVal = IsAlpha(k.vkey) ? LString::Fmt("'%c'", k.vkey) : LString::Fmt("%i", k.vkey);

		LgiTrace("%s/%p::HandleViewKey vkey=%s c16=%i ischar=%i %s%s%s%s (d->Focus=%s/%p)\n",
			v->GetClass(), v,
			keyName ? keyName : keyVal.Get(), k.c16,
			k.IsChar,
			(char*)(k.Down()?" Down":" Up"),
			(char*)(k.Shift()?" Shift":""),
			(char*)(k.Alt()?" Alt":""),
			(char*)(k.Ctrl()?" Ctrl":""),
			d->Focus?d->Focus->GetClass():0, d->Focus);
	}
	#endif

	// Any window in a popup always gets the key...
	for (auto p = v->GetParent(); p; p = p->GetParent())
	{
		if (dynamic_cast<LPopup*>(p))
		{
			#if DEBUG_HANDLEVIEWKEY
			if (Debug)
				LgiTrace("\tSending key to popup\n");
			#endif
			
			return v->OnKey(k);
		}
	}

	// Give key to popups
	if (LAppInst &&
		LAppInst->GetMouseHook() &&
		LAppInst->GetMouseHook()->OnViewKey(v, k))
	{
		#if DEBUG_HANDLEVIEWKEY
		if (Debug)
			LgiTrace("\tMouseHook got key\n");
		#endif
		goto AllDone;
	}

	// Allow any hooks to see the key...
	for (int i=0; i<d->Hooks.Length(); i++)
	{
		#if DEBUG_HANDLEVIEWKEY
		// if (Debug) LgiTrace("\tHook[%i]\n", i);
		#endif
		if (d->Hooks[i].Flags & LKeyEvents)
		{
			LView *Target = d->Hooks[i].Target;
			#if DEBUG_HANDLEVIEWKEY
			if (Debug)
				LgiTrace("\tHook[%i].Target=%p %s\n", i, Target, Target->GetClass());
			#endif
			if (Target->OnViewKey(v, k))
			{
				Status = true;
				
				#if DEBUG_HANDLEVIEWKEY
				if (Debug)
					LgiTrace("\tHook[%i] ate '%c'(%i) down=%i alt=%i ctrl=%i sh=%i\n", i, SafePrint, k.c16, k.Down(), k.Alt(), k.Ctrl(), k.Shift());
				#endif
				
				goto AllDone;
			}
		}
	}

	// Give the key to the window...
	if (v->OnKey(k))
	{
		#if DEBUG_HANDLEVIEWKEY
		if (Debug)
			LgiTrace("\tView ate '%c'(%i) down=%i alt=%i ctrl=%i sh=%i\n",
				SafePrint, k.c16, k.Down(), k.Alt(), k.Ctrl(), k.Shift());
		#endif
		
		Status = true;
		goto AllDone;
	}
	#if DEBUG_HANDLEVIEWKEY
	else if (Debug)
		LgiTrace("\t%s didn't eat '%c'(%i) down=%i alt=%i ctrl=%i sh=%i\n",
			v->GetClass(), SafePrint, k.c16, k.Down(), k.Alt(), k.Ctrl(), k.Shift());
	#endif
	
	// Window didn't want the key...
	switch (k.vkey)
	{
		case LK_RETURN:
		#ifdef LK_KEYPADENTER
		case LK_KEYPADENTER:
		#endif
		{
			Ctrl = _Default;
			break;
		}
		case LK_ESCAPE:
		{
			Ctrl = FindControl(IDCANCEL);
			break;
		}
	}

	if (Ctrl)
	{
		if (Ctrl->Enabled())
		{
			if (Ctrl->OnKey(k))
			{
				Status = true;

				#if DEBUG_HANDLEVIEWKEY
				if (Debug)
					LgiTrace("\tDefault Button ate '%c'(%i) down=%i alt=%i ctrl=%i sh=%i\n",
						SafePrint, k.c16, k.Down(), k.Alt(), k.Ctrl(), k.Shift());
				#endif
				
				goto AllDone;
			}
			// else printf("OnKey()=false\n");
		}
		// else printf("Ctrl=disabled\n");
	}
	#if DEBUG_HANDLEVIEWKEY
	else if (Debug)
		LgiTrace("\tNo default ctrl to handle key.\n");
	#endif
	
	if (Menu)
	{
		Status = Menu->OnKey(v, k);
		if (Status)
		{
			#if DEBUG_HANDLEVIEWKEY
			if (Debug)
				LgiTrace("\tMenu ate '%c' down=%i alt=%i ctrl=%i sh=%i\n", k.c16, k.Down(), k.Alt(), k.Ctrl(), k.Shift());
			#endif
		}
	}
	
	// Tab through controls
	if (k.vkey == LK_TAB && k.Down() && !k.IsChar)
	{
		LViewI *Wnd = GetNextTabStop(v, k.Shift());
		#if DEBUG_HANDLEVIEWKEY
		if (Debug)
			LgiTrace("\tTab moving focus shift=%i Wnd=%p\n", k.Shift(), Wnd);
		#endif
		if (Wnd)
			Wnd->Focus(true);
	}

	// Control shortcut?
	if (k.Down() && k.Alt() && k.c16 > ' ')
	{
		ShortcutMap Map;
		BuildShortcuts(Map);
		LViewI *c = Map.Find(ToUpper(k.c16));
		if (c)
		{
			c->OnNotify(c, LNotifyActivate);
			return true;
		}
	}

AllDone:
	if (d)
		d->LastKey = k;

	return Status;
}


void LWindow::Raise()
{
	if (Wnd)
		gtk_window_present(Wnd);
}


LWindowZoom LWindow::GetZoom()
{
	switch (d->State)
	{
		case GDK_WINDOW_STATE_ICONIFIED:
			return LZoomMin;
		case GDK_WINDOW_STATE_MAXIMIZED:
			return LZoomMax;
		default:
			break;
	}

	return LZoomNormal;
}

void LWindow::SetZoom(LWindowZoom i)
{
	if (!Wnd)
	{
		// LgiTrace("%s:%i - No window.\n", _FL);
		return;
	}
	

	ThreadCheck();

	switch (i)
	{
		case LZoomMin:
		{
			gtk_window_iconify(Wnd);
			break;
		}
		case LZoomNormal:
		{
			gtk_window_deiconify(Wnd);
			gtk_window_unmaximize(Wnd);
			break;
		}
		case LZoomMax:
		{
			gtk_window_maximize(Wnd);
			break;
		}
		default:
		{
			LgiTrace("%s:%i - Error: unsupported zoom.\n", _FL);
			break;
		}
	}
}

LViewI *LWindow::GetDefault()
{
	return _Default;
}

void LWindow::SetDefault(LViewI *v)
{
	if (v &&
		v->GetWindow() == this)
	{
		if (_Default != v)
		{
			LViewI *Old = _Default;
			_Default = v;

			if (Old) Old->Invalidate();
			if (_Default) _Default->Invalidate();
		}
	}
	else
	{
		_Default = 0;
	}
}

bool LWindow::SetTitleBar(bool ShowTitleBar)
{
	d->ShowTitleBar = ShowTitleBar;
	if (Wnd)
	{
		ThreadCheck();
		gtk_window_set_decorated(Wnd, ShowTitleBar);
	}
	
	return true;
}

bool LWindow::Name(const char *n)
{
	if (Wnd)
	{
		ThreadCheck();
		gtk_window_set_title(Wnd, n);
	}

	return LBase::Name(n);
}

const char *LWindow::Name()
{
	return LBase::Name();
}

struct CallbackParams
{
	LRect Menu;
	int Depth;
	
	CallbackParams()
	{
		Menu.ZOff(-1, -1);
		Depth = 0;
	}
};

void ClientCallback(GtkWidget *w, CallbackParams *p)
{
	const char *Name = gtk_widget_get_name(w);
	if (Name && !_stricmp(Name, "GtkMenuBar"))
	{
		GtkAllocation alloc = {0};
		gtk_widget_get_allocation(w, &alloc);
		p->Menu.ZOff(alloc.width-1, alloc.height-1);
		// LgiTrace("GtkMenuBar = %s\n", p->Menu.GetStr());
	}
	
	if (!p->Menu.Valid())
	{
		p->Depth++;
		if (GTK_IS_CONTAINER(w))
			gtk_container_forall(GTK_CONTAINER(w), (GtkCallback)ClientCallback, p);
		p->Depth--;
	}
}

LPoint LWindow::GetDpi() const
{
	return LScreenDpi();
}

LPointF LWindow::GetDpiScale()
{
	auto Dpi = GetDpi();
	return LPointF((double)Dpi.x/96.0, (double)Dpi.y/96.0);
}

LRect &LWindow::GetClient(bool ClientSpace)
{
	static LRect r;
	
	if (_RootAlloc.Valid())
	{	
		if (ClientSpace)
			r = _RootAlloc.ZeroTranslate();
		else
			r = _RootAlloc;
	}
	else
	{
		// Use something vaguely plausible before we're mapped
		r = LView::GetClient(ClientSpace);
	}

	#if 0
	if (Wnd)
	{
		CallbackParams p;
		gtk_container_forall(GTK_CONTAINER(Wnd), (GtkCallback)ClientCallback, &p);
		if (p.Menu.Valid())
		{
			if (ClientSpace)
				r.y2 -= p.Menu.Y();
			else
				r.y1 += p.Menu.Y();
		}
	}
	#endif

	return r;
}

bool LWindow::SerializeState(LDom *Store, const char *FieldName, bool Load)
{
	if (!Store || !FieldName)
	{
		LgiTrace("%s:%i - missing param\n", _FL);
		return false;
	}

	LVariant v;
	if (Load)
	{
		if (Store->GetValue(FieldName, v) && v.Str())
		{
			LRect Position(0, 0, -1, -1);
			LWindowZoom State = LZoomNormal;

			auto vars = LString(v.Str()).SplitDelimit(";");
			for (auto var: vars)
			{
				auto parts = var.SplitDelimit("=", 1);
				if (parts.Length() == 2)
				{
					if (parts[0].Equals("State"))
						State = (LWindowZoom)parts[1].Int();
					else if (parts[0].Equals("Pos"))
						Position.SetStr(parts[1]);
				}
				else return false;
			}
			
			if (Position.Valid())
			{
				// printf("SerializeState setpos %s\n", Position.GetStr());
				SetPos(Position);
			}
			
			SetZoom(State);
		}
		else return false;
	}
	else
	{
		LPoint size = d->lastKnownSize;
		if (GTK_IS_WINDOW(Wnd))
		{
			gint sx = 0, sy = 0;
			gtk_window_get_size(Wnd, &sx, &sy);
			if (sx && sy)
			{
				size.x = sx;
				size.y = sy;
			}
		}
		
		LRect r(0, 0, size.x-1, size.y-1);

		LWindowZoom State = GetZoom();
		auto s = LString::Fmt("State=%i;Pos=%s", (int)State, r.GetStr());
		// printf("SerializeState store: %s, gtk=%i,%i\n", s.Get(), size.x, size.y);
		if (!Store->SetValue(FieldName, v = s))
			return false;
	}

	return true;
}

LRect &LWindow::GetPos()
{
	return Pos;
}

bool LWindow::SetPos(LRect &p, bool Repaint)
{
	Pos = p;
	if (Wnd)
	{
		ThreadCheck();
		
		gtk_window_resize(Wnd, MAX(1, Pos.X()), Pos.Y());
		gtk_window_move(Wnd, Pos.x1, Pos.y1);
	}

	OnPosChange();
	return true;
}

void LWindow::OnChildrenChanged(LViewI *Wnd, bool Attaching)
{
	// Force repour
	d->Size.x = d->Size.y = -1;
}

void LWindow::OnCreate()
{
	AttachChildren();
}

void LWindow::OnPaint(LSurface *pDC)
{
	pDC->Colour(L_MED);
	pDC->Rectangle();
}

void LWindow::OnPosChange()
{
	LView::OnPosChange();

	if (d->Size.x != X() ||	d->Size.y != Y())
	{
		PourAll();
		d->Size.x = X();
		d->Size.y = Y();
	}
}

#define IsTool(v) \
	( \
		dynamic_cast<LView*>(v) \
		&& \
		dynamic_cast<LView*>(v)->_IsToolBar \
	)

void LWindow::PourAll()
{
	LRect c;
	if (_Root)
		c = GtkGetPos(_Root).ZeroTranslate();
	else
		c = GetClient();
		
	if (c.X() < 20 || c.Y() < 20)
	{
		LOG_POUR("%s:%i - window size too small.\n", _FL);
		return; // IDK, GTK is weird sometimes... filter out low sizes.
	}

	LRegion Client(c);
	LViewI *MenuView = 0;
	LOG_POUR("%s:%i - PourAll client=%s.\n", _FL, c.GetStr());

	LRegion Update(Client);
	bool HasTools = false;
	LViewI *v;
	List<LViewI>::I Lst = Children.begin();

	{
		LRegion Tools;
		
		for (v = *Lst; v; v = *++Lst)
		{
			bool IsMenu = MenuView == v;
			LOG_POUR("\t1) v=%s(%s) menu=%i tool=%i.\n", v->GetClass(), v->Name(), IsMenu, IsTool(v));
			if (!IsMenu && IsTool(v))
			{
				LRect OldPos = v->GetPos();
				if (OldPos.Valid())
					Update.Union(&OldPos);
				
				if (HasTools)
				{
					// 2nd and later toolbars
					if (v->Pour(Tools))
					{
						if (!v->Visible())
						{
							v->Visible(true);
						}

						auto vpos = v->GetPos();
						if (OldPos != vpos)
						{
							// position has changed update...
							v->Invalidate();
						}

						// Has it increased the size of the toolbar area?
						auto b = Tools.Bound();
						if (vpos.y2 >= b.y2)
						{
							LRect Bar = Client;
							Bar.y2 = vpos.y2;
							Client.Subtract(&Bar);
							LOG_POUR("\t\t1) IncreaseToolbar=%s\n", Bar.GetStr());
						}

						Tools.Subtract(&vpos);
						Update.Subtract(&vpos);
						LOG_POUR("\t\t1) v=%s(%s) vpos=%s\n", v->GetClass(), v->Name(), vpos.GetStr());
					}
				}
				else
				{
					// First toolbar
					if (v->Pour(Client))
					{
						HasTools = true;

						if (!v->Visible())
						{
							v->Visible(true);
						}

						if (OldPos != v->GetPos())
						{
							v->Invalidate();
						}

						LRect pos = v->GetPos();
						LRect bar = pos;
						bar.x2 = GdcD->X()-1;
						LOG_POUR("\t\t1) %s(%s) = %s (bar=%s)\n", v->GetClass(), v->Name(), pos.GetStr(), bar.GetStr());

						Tools = bar;
						Tools.Subtract(&pos);
						Client.Subtract(&bar);
						// Update.Subtract(&bar);
					}
				}
			}
		}
	}

	Lst = Children.begin();
	for (LViewI *v = *Lst; v; v = *++Lst)
	{
		bool IsMenu = MenuView == v;
		if (!IsMenu && !IsTool(v))
		{
			LRect OldPos = v->GetPos();
			if (OldPos.Valid())
				Update.Union(&OldPos);

			if (v->Pour(Client))
			{
				// LRect p = v->GetPos();
				// LgiTrace("%s = %s\n", v->GetClass(), p.GetStr());
				if (!v->Visible())
					v->Visible(true);

				v->Invalidate();

				Client.Subtract(&v->GetPos());
				Update.Subtract(&v->GetPos());
			}
			else
			{
				// non-pourable
			}
		}
	}
	
	for (int i=0; i<Update.Length(); i++)
		Invalidate(Update[i]);
}

LMessage::Param LWindow::OnEvent(LMessage *m)
{
	switch (m->Msg())
	{
		case M_CLOSE:
		{
			if (OnRequestClose(false))
			{
				Quit();
				return 0;
			}
			break;
		}
		case M_DND_UPDATE_FORMATS:
		{
			if (d->dndFormatsDirty)
			{
				auto wid = GTK_WIDGET(Wnd);
				d->dndFormatsDirty = false;
				
				LArray<Gtk::GtkTargetEntry> targets;
				LString::Array fmts;
				/* auto allFlags =
					(Gtk::GtkTargetFlags)
					(Gtk::GTK_TARGET_SAME_APP |
					Gtk::GTK_TARGET_SAME_WIDGET |
					Gtk::GTK_TARGET_OTHER_APP |
					Gtk::GTK_TARGET_OTHER_WIDGET); */
				for (auto p: d->dndFormats)
				{
					targets.Add({(Gtk::gchar*)p.key, 0, 0});
					fmts.Add(p.key);
				}
						
				if (targets.Length())
				{
					/*
					LgiTrace("%s:%i - gtk_drag_dest_set on %s, fmt=%s\n",
						_FL, GetClass(), LString(", ").Join(fmts).Get());
					*/

					Gtk::gtk_drag_dest_set(	wid,
											Gtk::GTK_DEST_DEFAULT_DROP,
											targets.AddressOf(),
											targets.Length(),
											(Gtk::GdkDragAction)
											(Gtk::GDK_ACTION_COPY |
												Gtk::GDK_ACTION_MOVE |
												Gtk::GDK_ACTION_LINK));
				}
				else
				{
					LgiTrace("%s:%i - gtk_drag_dest_unset on %s\n", _FL, GetClass());
					Gtk::gtk_drag_dest_unset(wid);
				}
			}
			break;
		}
	}

	return LView::OnEvent(m);
}

bool LWindow::RegisterHook(LView *Target, LWindowHookType EventType, int Priority)
{
	bool Status = false;
	
	if (Target && EventType)
	{
		int i = d->GetHookIndex(Target, true);
		if (i >= 0)
		{
			d->Hooks[i].Flags = EventType;
			Status = true;
		}
	}
	
	return Status;
}

bool LWindow::UnregisterHook(LView *Target)
{
	int i = d->GetHookIndex(Target);
	if (i >= 0)
	{
		d->Hooks.DeleteAt(i);
		return true;
	}
	return false;
}

void LWindow::OnFrontSwitch(bool b)
{
}

LViewI *LWindow::GetFocus()
{
	return d->Focus;
}

#if DEBUG_SETFOCUS
static LAutoString DescribeView(LViewI *v)
{
	if (!v)
		return LAutoString(NewStr("NULL"));

	char s[512];
	int ch = 0;
	LArray<LViewI*> p;
	for (LViewI *i = v; i; i = i->GetParent())
	{
		p.Add(i);
	}
	for (int n=MIN(3, p.Length()-1); n>=0; n--)
	{
		char Buf[256] = "";
		if (!stricmp(v->GetClass(), "LMdiChild"))
			sprintf(Buf, "'%s'", v->Name());
		v = p[n];
		
		ch += sprintf_s(s + ch, sizeof(s) - ch, "%s>%s", Buf, v->GetClass());
	}
	return LAutoString(NewStr(s));
}
#endif

void LWindow::SetFocus(LViewI *ctrl, FocusType type)
{
	#if DEBUG_SETFOCUS
	const char *TypeName = NULL;
	switch (type)
	{
		case GainFocus: TypeName = "Gain"; break;
		case LoseFocus: TypeName = "Lose"; break;
		case ViewDelete: TypeName = "Delete"; break;
	}
	#endif

	switch (type)
	{
		case GainFocus:
		{
			if (d->Focus == ctrl)
			{
				#if DEBUG_SETFOCUS
				auto _ctrl = DescribeView(ctrl);
				LgiTrace("SetFocus(%s, %s) already has focus.\n", _ctrl.Get(), TypeName);
				#endif
				return;
			}

			if (d->Focus)
			{
				auto gv = d->Focus->GetLView();
				if (gv)
				{
					#if DEBUG_SETFOCUS
					auto _foc = DescribeView(d->Focus);
					LgiTrace(".....defocus LView: %s\n", _foc.Get());
					#endif
					gv->_Focus(false);
				}
				else if (IsActive())
				{
					#if DEBUG_SETFOCUS
					auto _foc = DescribeView(d->Focus);
					LgiTrace(".....defocus view: %s (active=%i)\n", _foc.Get(), IsActive());
					#endif
					d->Focus->OnFocus(false);
					d->Focus->Invalidate();
				}
			}

			d->Focus = ctrl;

			if (d->Focus)
			{
				#if DEBUG_SETFOCUS
				static int Count = 0;
				#endif
				
				LView *gv = d->Focus->GetLView();
				if (gv)
				{
					#if DEBUG_SETFOCUS
					auto _set = DescribeView(d->Focus);
					LgiTrace("LWindow::SetFocus(%s, %s) %i focusing LView\n",
						_set.Get(),
						TypeName,
						Count++);
					#endif

					gv->_Focus(true);
				}
				else if (IsActive())
				{			
					#if DEBUG_SETFOCUS
					auto _set = DescribeView(d->Focus);
					LgiTrace("LWindow::SetFocus(%s, %s) %i focusing nonGView (active=%i)\n",
						_set.Get(),
						TypeName,
						Count++,
						IsActive());
					#endif

					d->Focus->OnFocus(true);
					d->Focus->Invalidate();
				}
			}
			break;
		}
		case LoseFocus:
		{
			#if DEBUG_SETFOCUS
			auto _Ctrl = DescribeView(d->Focus);
			auto _Focus = DescribeView(d->Focus);
			LgiTrace("LWindow::SetFocus(%s, %s) d->Focus=%s\n",
				_Ctrl.Get(),
				TypeName,
				_Focus.Get());
			#endif
			if (ctrl == d->Focus)
			{
				d->Focus = NULL;
			}
			break;
		}
		case ViewDelete:
		{
			if (ctrl == d->Focus)
			{
				#if DEBUG_SETFOCUS
				auto _Ctrl = DescribeView(d->Focus);
				LgiTrace("LWindow::SetFocus(%s, %s) on delete\n",
					_Ctrl.Get(),
					TypeName);
				#endif
				d->Focus = NULL;
			}
			break;
		}
	}
}

bool LWindow::SetWillFocus(bool f)
{
	d->WillFocus = f;
	if (Wnd)
	{
		if (f)
		{
		}
		else
		{
			gtk_window_set_type_hint(Wnd, GDK_WINDOW_TYPE_HINT_POPUP_MENU);
			// printf("%s:%i - gtk_window_set_type_hint=GDK_WINDOW_TYPE_HINT_POPUP_MENU.\n", _FL);
		}
	}

	return true;
}

void LWindow::SetDragHandlers(bool On)
{
}

void LWindow::SetParent(LViewI *p)
{
	LView::SetParent(p);
	if (p && Wnd)
	{
		auto pHnd = p->WindowHandle();
		if (!pHnd)
			LgiTrace("%s:%i - SetParent() - no pHnd from %s.\n", _FL, p->GetClass());
		else if (!GTK_IS_WINDOW(Wnd))
			LgiTrace("%s:%i - SetParent() - GTK_IS_WINDOW failed.\n", _FL);
		else
			gtk_window_set_transient_for(GTK_WINDOW(Wnd), pHnd);
	}
}

bool LWindow::IsAttached()
{
	return	d->AttachState == LAttaching ||
			d->AttachState == LAttached;
}

void LWindow::OnTrayClick(LMouse &m)
{
	if (m.Down() || m.IsContextMenu())
	{
		LSubMenu RClick;
		OnTrayMenu(RClick);
		if (GetMouse(m, true))
		{
			#if WINNATIVE
			SetForegroundWindow(Handle());
			#endif
			int Result = RClick.Float(this, m.x, m.y);
			#if WINNATIVE
			PostMessage(Handle(), WM_NULL, 0, 0);
			#endif
			OnTrayMenuResult(Result);
		}
	}
}

void LWindow::Quit(bool DontDelete)
{
	ThreadCheck();
	
	if (Wnd)
	{
		d->AttachState = LDetaching;
		auto wnd = Wnd;
		Wnd = NULL;
		gtk_widget_destroy(GTK_WIDGET(wnd));
	}
}


void LWindow::SetAlwaysOnTop(bool b)
{
}
