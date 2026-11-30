#ifndef LGI_GTK_PRINT_GEOMETRY_H
#define LGI_GTK_PRINT_GEOMETRY_H

inline LRect LGtkPrintableRect(Gtk::GtkPageSetup *setup, double width, double height,
	double top, double bottom, double left, double right, bool fullPage)
{
	double st = Gtk::gtk_page_setup_get_top_margin(setup, Gtk::GTK_UNIT_POINTS);
	double sb = Gtk::gtk_page_setup_get_bottom_margin(setup, Gtk::GTK_UNIT_POINTS);
	double sl = Gtk::gtk_page_setup_get_left_margin(setup, Gtk::GTK_UNIT_POINTS);
	double sr = Gtk::gtk_page_setup_get_right_margin(setup, Gtk::GTK_UNIT_POINTS);
	double ht = top, hb = bottom, hl = left, hr = right;
	switch (Gtk::gtk_page_setup_get_orientation(setup))
	{
		case Gtk::GTK_PAGE_ORIENTATION_LANDSCAPE:
			hl = bottom; hr = top; ht = left; hb = right;
			sl = sb; sr = st;
			st = Gtk::gtk_page_setup_get_left_margin(setup, Gtk::GTK_UNIT_POINTS);
			sb = Gtk::gtk_page_setup_get_right_margin(setup, Gtk::GTK_UNIT_POINTS);
			break;
		case Gtk::GTK_PAGE_ORIENTATION_REVERSE_PORTRAIT:
			hl = right; hr = left; ht = bottom; hb = top;
			std::swap(sl, sr); std::swap(st, sb);
			break;
		case Gtk::GTK_PAGE_ORIENTATION_REVERSE_LANDSCAPE:
			hl = top; hr = bottom; ht = right; hb = left;
			sl = st; sr = sb;
			st = Gtk::gtk_page_setup_get_right_margin(setup, Gtk::GTK_UNIT_POINTS);
			sb = Gtk::gtk_page_setup_get_left_margin(setup, Gtk::GTK_UNIT_POINTS);
			break;
		default: break;
	}
	if (fullPage)
		sl = sr = st = sb = 0;
	return LRect(
		MAX(0, (int)ceil(hl - sl)),
		MAX(0, (int)ceil(ht - st)),
		MIN((int)width - 1, (int)floor(width - MAX(0.0, hr - sr)) - 1),
		MIN((int)height - 1, (int)floor(height - MAX(0.0, hb - sb)) - 1));
}

#endif
