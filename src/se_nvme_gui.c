/*
 * se_nvme_gui.c: NVMe Secure Erase (GUI)
 * Author: Copyright (c) 2026 desertwitch (dezertwitsh@gmail.com)
 * Based on: nvme-cli 2.16 - (c) 2015 NVMe-CLI Authors (GPL v2.0)
 */
#ifdef HAVE_CONFIG_H
#include <config.h> /* HAVE_LIBNVME */
#endif

#ifdef HAVE_LIBNVME

#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <ncurses.h>
#include <panel.h>
#include <unistd.h>
#include <errno.h>
#include <libnvme.h>

#include "nwipe.h"
#include "context.h"
#include "gui.h"
#include "logging.h"
#include "se_nvme.h"
#include "se_nvme_gui.h"
#include "create_pdf.h"
#include "miscellaneous.h"

extern int terminate_signal;
extern int tft_saver;
extern WINDOW* main_window;
extern WINDOW* footer_window;
extern PANEL* footer_panel;
extern PANEL* header_panel;
extern PANEL* main_panel;
extern PANEL* options_panel;
extern PANEL* stats_panel;
extern nwipe_thread_data_ptr_t* global_nwipe_thread_data_ptr;
extern char** p_end_wipe_footer;

#ifdef HAVE_NVME_SANITIZE_SANACT_EXIT_MEDIA_VERIF
#define NWIPE_GUI_SE_NVME_ACTION_COUNT 5
#else
#define NWIPE_GUI_SE_NVME_ACTION_COUNT 4
#endif

#define NWIPE_GUI_SE_NVME_ACTION_DESC_LINES 4

typedef struct
{
    enum nvme_sanitize_sanact sanact;
    const char* label;
    const char* desc_lines[NWIPE_GUI_SE_NVME_ACTION_DESC_LINES];
    int desc_count;
} nwipe_gui_se_nvme_action_t;

static const char* nwipe_gui_se_nvme_title = " NVMe Sanitize ";

static const nwipe_gui_se_nvme_action_t nwipe_gui_se_nvme_actions[NWIPE_GUI_SE_NVME_ACTION_COUNT] = {
    { NVME_SANITIZE_SANACT_START_BLOCK_ERASE,
      "Block Erase",
      { "Erases all data using the device's native erase",
        "capabilities. Completes quickly and includes areas",
        "otherwise not reachable with regular erase methods.",
        NULL },
      3 },
    { NVME_SANITIZE_SANACT_START_CRYPTO_ERASE,
      "Crypto Erase",
      { "Erases all data by destroying the key that",
        "protects the encrypted contents. The fastest",
        "method, ideal for modern devices with hardware",
        "encryption; provides highest level of security." },
      4 },
    { NVME_SANITIZE_SANACT_START_OVERWRITE,
      "Overwrite",
      { "Erases all data by writing a pattern over every",
        "area of the device. Can be extremely slow while",
        "increasing wear; do prefer Block Erase or Crypto",
        "Erase methods if the target device supports them." },
      4 },
    { NVME_SANITIZE_SANACT_EXIT_FAILURE,
      "Exit Failure Mode",
      { "Clears a previously failed sanitize status and",
        "restores the device so that new actions can be",
        "started; exiting frozen sanitize failure states.",
        NULL },
      3 },
#ifdef HAVE_NVME_SANITIZE_SANACT_EXIT_MEDIA_VERIF
    { NVME_SANITIZE_SANACT_EXIT_MEDIA_VERIF,
      "Exit Media Verification",
      { "Leaves the verification state that is entered",
        "by some devices upon completing sanitize methods.",
        NULL,
        NULL },
      2 },
#endif
}; /* nwipe_gui_se_nvme_actions */

static int nwipe_gui_se_nvme_action_supported( nwipe_se_nvme_ctx* san, enum nvme_sanitize_sanact act )
{
    switch( act )
    {
        case NVME_SANITIZE_SANACT_START_BLOCK_ERASE:
            return san->cap_block_erase;
        case NVME_SANITIZE_SANACT_START_CRYPTO_ERASE:
            return san->cap_crypto_erase;
        case NVME_SANITIZE_SANACT_START_OVERWRITE:
            return san->cap_overwrite;
        case NVME_SANITIZE_SANACT_EXIT_FAILURE:
#ifdef HAVE_NVME_SANITIZE_SANACT_EXIT_MEDIA_VERIF
        case NVME_SANITIZE_SANACT_EXIT_MEDIA_VERIF:
#endif
            return 1; /* Always allowed */
        default:
            return 0;
    }
} /* nwipe_gui_se_nvme_action_supported */

static const char* nwipe_gui_se_nvme_status_str( nwipe_se_nvme_ctx* san )
{
    switch( san->state )
    {
        case NWIPE_SE_NVME_STATE_NEVER_SANITIZED:
            return "Never Sanitized";
        case NWIPE_SE_NVME_STATE_SUCCESS:
            return "Sanitized (Success)";
        case NWIPE_SE_NVME_STATE_IN_PROGRESS:
            return "Sanitizing (In Progress)";
        case NWIPE_SE_NVME_STATE_FAILURE:
            return "Sanitize Failed";
        case NWIPE_SE_NVME_STATE_UNKNOWN:
        default:
            return "Unknown";
    }
} /* nwipe_gui_se_nvme_status_str */

static const char* nwipe_gui_se_nvme_action_str( enum nvme_sanitize_sanact act )
{
    for( int i = 0; i < NWIPE_GUI_SE_NVME_ACTION_COUNT; i++ )
    {
        if( nwipe_gui_se_nvme_actions[i].sanact == act )
            return nwipe_gui_se_nvme_actions[i].label;
    }
    return "Unknown";
} /* nwipe_gui_se_nvme_action_str */

/*
 * Sets the device context erase method from a NVMe sanitize action.
 * Returns 1 when a known secure erase method was set.
 * Returns 0 when NWIPE_SECURE_ERASE_METHOD_UNKNOWN was set.
 */
static int nwipe_gui_se_nvme_set_context_method( nwipe_context_t* ctx, enum nvme_sanitize_sanact act )
{
    switch( act )
    {
        case NVME_SANITIZE_SANACT_START_BLOCK_ERASE:
            ctx->secure_erase_method = NWIPE_SECURE_ERASE_METHOD_BLOCK;
            return 1;

        case NVME_SANITIZE_SANACT_START_CRYPTO_ERASE:
            ctx->secure_erase_method = NWIPE_SECURE_ERASE_METHOD_CRYPTO;
            return 1;

        case NVME_SANITIZE_SANACT_START_OVERWRITE:
            ctx->secure_erase_method = NWIPE_SECURE_ERASE_METHOD_OVERWRITE;
            return 1;

        default:
            /* Keep this to prevent a stale method from a previous run */
            ctx->secure_erase_method = NWIPE_SECURE_ERASE_METHOD_UNKNOWN;
            return 0;
    }
} /* nwipe_gui_se_nvme_set_context_method */

static void nwipe_gui_se_nvme_print_device( nwipe_context_t* ctx,
                                            nwipe_se_nvme_ctx* san,
                                            WINDOW* win,
                                            int* y,
                                            int x,
                                            enum nvme_sanitize_sanact* act )
{
    mvwprintw( win,
               ( *y )++,
               x,
               "Controller: %s (%s / %s) [0x%02x]",
               san->ctrl_path,
               ctx->device_model ? ctx->device_model : "?",
               ctx->device_serial_no[0] ? ctx->device_serial_no : "?",
               (unsigned) san->state_raw );

    if( act )
        mvwprintw( win, ( *y )++, x, "Action: %s", nwipe_gui_se_nvme_action_str( *act ) );
} /* nwipe_gui_se_nvme_print_device */

static void nwipe_gui_se_nvme_progress_bar( WINDOW* win, int y, int x, int width, int pct )
{
    int filled;
    char bar[64];

    if( width > (int) sizeof( bar ) - 1 )
        width = (int) sizeof( bar ) - 1;

    if( width < 0 )
        width = 0;

    filled = ( pct * width ) / 100;

    if( filled < 0 )
        filled = 0;

    if( filled > width )
        filled = width;

    memset( bar, '#', (size_t) filled );
    memset( bar + filled, '-', (size_t) ( width - filled ) );

    bar[width] = '\0';
    mvwprintw( win, y, x, "[%s]", bar );
} /* nwipe_gui_se_nvme_progress_bar */

static void
nwipe_gui_se_nvme_show_error( nwipe_context_t* ctx, nwipe_se_nvme_ctx* san, const char* line1, const char* error_msg )
{
    const char* ftr = "Enter=Return";

    werase( footer_window );
    nwipe_gui_amend_footer_window( ftr, "" );
    wrefresh( footer_window );

    do
    {
        int yy = 2;
        int tab1 = 2;
        int keystroke;

        werase( main_window );
        nwipe_gui_create_all_windows_on_terminal_resize( 0, ftr, "" );

        nwipe_gui_se_nvme_print_device( ctx, san, main_window, &yy, tab1, NULL );
        yy++;

        if( line1 )
            mvwprintw( main_window, yy++, tab1, "%s", line1 );
        if( error_msg && error_msg[0] )
            mvwprintw( main_window, yy++, tab1, "Error message: %s", error_msg );

        yy++;
        mvwprintw( main_window, yy++, tab1, "State machine was at: %s", nwipe_gui_se_nvme_status_str( san ) );
        mvwprintw( main_window, yy++, tab1, "Do not derive a sanitize success/failure from this diagnostic value." );

        yy++;
        mvwprintw( main_window, yy++, tab1, "Press Enter to leave this screen..." );

        box( main_window, 0, 0 );
        nwipe_gui_title( main_window, nwipe_gui_se_nvme_title );
        wrefresh( main_window );

        timeout( 250 );
        keystroke = getch();
        timeout( -1 );

        switch( keystroke )
        {
            case KEY_ENTER:
            case 10:
            case KEY_BACKSPACE:
            case KEY_BREAK:
            case 27: /* ESC */
                return;
        }
    } while( terminate_signal != 1 );
} /* nwipe_gui_se_nvme_show_error */

static int nwipe_gui_se_nvme_select_action( nwipe_context_t* ctx, nwipe_se_nvme_ctx* san )
{
    const char* ftr = "J=Down K=Up Space|Enter=Select ESC=Cancel";
    int focus = 0;

    werase( footer_window );
    nwipe_gui_amend_footer_window( ftr, "" );
    wrefresh( footer_window );

    do
    {
        int ly = 2;
        int ry = 2;
        int keystroke;
        const int tab1 = 2;
        const int tab2 = 30;

        werase( main_window );
        nwipe_gui_create_all_windows_on_terminal_resize( 0, ftr, "" );

        nwipe_gui_se_nvme_print_device( ctx, san, main_window, &ly, tab1, NULL );
        ly++;

        ry = ly;

        for( int i = 0; i < NWIPE_GUI_SE_NVME_ACTION_COUNT; i++ )
        {
            if( nwipe_gui_se_nvme_action_supported( san, nwipe_gui_se_nvme_actions[i].sanact ) )
            {
                mvwprintw( main_window, ly + i, tab1, "  %s", nwipe_gui_se_nvme_actions[i].label );
            }
            else
            {
                wattron( main_window, A_DIM );
                mvwprintw( main_window, ly + i, tab1, "  %s (n/a)", nwipe_gui_se_nvme_actions[i].label );
                wattroff( main_window, A_DIM );
            }
        }

        mvwaddch( main_window, ly + focus, tab1, ACS_RARROW );

        if( nwipe_gui_se_nvme_action_supported( san, nwipe_gui_se_nvme_actions[focus].sanact ) )
        {
            for( int d = 0; d < nwipe_gui_se_nvme_actions[focus].desc_count; d++ )
                mvwprintw( main_window, ry + d, tab2, "%s", nwipe_gui_se_nvme_actions[focus].desc_lines[d] );
        }
        else
        {
            mvwprintw( main_window, ry, tab2, "Device does not support this sanitize action." );
        }

        box( main_window, 0, 0 );
        nwipe_gui_title( main_window, nwipe_gui_se_nvme_title );
        wrefresh( main_window );

        timeout( 250 );
        keystroke = getch();
        timeout( -1 );

        switch( keystroke )
        {
            case KEY_DOWN:
            case 'j':
            case 'J':
                if( focus < NWIPE_GUI_SE_NVME_ACTION_COUNT - 1 )
                    focus++;
                break;

            case KEY_UP:
            case 'k':
            case 'K':
                if( focus > 0 )
                    focus--;
                break;

            case KEY_ENTER:
            case ' ':
            case 10:
                if( nwipe_gui_se_nvme_action_supported( san, nwipe_gui_se_nvme_actions[focus].sanact ) )
                {
                    san->planned_sanact = nwipe_gui_se_nvme_actions[focus].sanact;
                    san->destructive_sanact = nwipe_se_nvme_sanact_is_destructive( san->planned_sanact );
                    return 1;
                }
                else
                {
                    beep();
                }
                break;

            case KEY_BACKSPACE:
            case KEY_BREAK:
            case 27:
                return 0;
        }

    } while( terminate_signal != 1 );

    return 0;
} /* nwipe_gui_se_nvme_select_action */

static int nwipe_gui_se_nvme_overwrite_opts( nwipe_context_t* ctx, nwipe_se_nvme_ctx* san )
{
    int focus = 0;
    const int menu_count = 3;
    const char* ftr = "J=Down K=Up +/-=Change Enter=Confirm ESC=Cancel";

    san->owpass = 0;
    san->oipbp = false;
    san->ovrpat = 0x00000000;

    werase( footer_window );
    nwipe_gui_amend_footer_window( ftr, "" );
    wrefresh( footer_window );

    do
    {
        int yy = 2;
        int keystroke;
        const int tab1 = 2;
        const int tab2 = 42;

        werase( main_window );
        nwipe_gui_create_all_windows_on_terminal_resize( 0, ftr, "" );

        nwipe_gui_se_nvme_print_device( ctx, san, main_window, &yy, tab1, &san->planned_sanact );
        yy++;

        mvwprintw( main_window, yy + 0, tab1, "  Overwrite Passes:" );
        mvwprintw( main_window, yy + 0, tab2, "%d", san->owpass + 1 );

        mvwprintw( main_window, yy + 1, tab1, "  Invert Between Passes:" );
        mvwprintw( main_window, yy + 1, tab2, "%s", san->oipbp ? "Yes" : "No" );

        mvwprintw( main_window, yy + 2, tab1, "  Overwrite Pattern:" );
        mvwprintw( main_window, yy + 2, tab2, "0x%08X", san->ovrpat );

        mvwaddch( main_window, yy + focus, tab1, ACS_RARROW );

        yy += menu_count + 1;
        mvwprintw( main_window, yy++, tab1, "Use +/- or left/right arrows to change values." );
        mvwprintw( main_window, yy++, tab1, "Press Enter to confirm your selected options..." );

        box( main_window, 0, 0 );
        nwipe_gui_title( main_window, nwipe_gui_se_nvme_title );
        wrefresh( main_window );

        timeout( 250 );
        keystroke = getch();
        timeout( -1 );

        switch( keystroke )
        {
            case KEY_DOWN:
            case 'j':
            case 'J':
                if( focus < menu_count - 1 )
                    focus++;
                break;

            case KEY_UP:
            case 'k':
            case 'K':
                if( focus > 0 )
                    focus--;
                break;

            case '+':
            case KEY_RIGHT:
                switch( focus )
                {
                    case 0:
                        if( san->owpass < 15 )
                            san->owpass++;
                        break;
                    case 1:
                        san->oipbp = true;
                        break;
                    case 2:
                        san->ovrpat += 1;
                        break;
                }
                break;

            case '-':
            case KEY_LEFT:
                switch( focus )
                {
                    case 0:
                        if( san->owpass > 0 )
                            san->owpass--;
                        break;
                    case 1:
                        san->oipbp = false;
                        break;
                    case 2:
                        san->ovrpat -= 1;
                        break;
                }
                break;

            case KEY_ENTER:
            case 10:
                return 1;

            case KEY_BACKSPACE:
            case KEY_BREAK:
            case 27:
                return 0;
        }

    } while( terminate_signal != 1 );

    return 0;
} /* nwipe_gui_se_nvme_overwrite_opts */

static void nwipe_gui_se_nvme_monitor( nwipe_context_t* ctx, nwipe_se_nvme_ctx* san )
{
    const char* ftr_progress_1 = *p_end_wipe_footer;
    const char* ftr_progress_2 = "A program exit will not abort the operation on the device";
    int poll_err = 0;
    int poll_err_prev = 0;
    int user_aborted = 0;
    int method_set = 0;
    int gui_blank = 0;

    /* Record start time (covers new & resumed erases). Wall clock for the
     * certificate's start date, elapsed-time clock for the duration. */
    nwipe_record_start_times( ctx );

    werase( footer_window );
    nwipe_gui_amend_footer_window( ftr_progress_1, ftr_progress_2 );
    wrefresh( footer_window );

    do
    {
        int yy;
        int keystroke;
        const int tab1 = 2;

        poll_err_prev = poll_err;
        poll_err = nwipe_se_nvme_poll( san );

        /* In case monitoring was resumed, set again the device context's method */
        if( !method_set && !poll_err && san->sanact > 0 )
        {
            method_set = nwipe_gui_se_nvme_set_context_method( ctx, san->sanact );
        }

        if( !poll_err )
        {
            ftr_progress_1 = *p_end_wipe_footer;
            ftr_progress_2 = "A program exit will not abort the operation on the device";
        }
        else
        {
            ftr_progress_1 = "Retrying... press CTRL+C to abort and exit Nwipe";
            ftr_progress_2 = "A program exit will not abort the operation on the device";
        }

    redraw:
        yy = 2;
        if( gui_blank == 0 )
        {
            if( !!( poll_err ) != !!( poll_err_prev ) ) /* Footer changed */
            {
                werase( footer_window );
                nwipe_gui_amend_footer_window( ftr_progress_1, ftr_progress_2 );
                wrefresh( footer_window );
            }

            werase( main_window );
            nwipe_gui_create_all_windows_on_terminal_resize( 0, ftr_progress_1, ftr_progress_2 );

            nwipe_gui_se_nvme_print_device( ctx, san, main_window, &yy, tab1, &san->sanact );
            yy++;

            mvwprintw( main_window, yy++, tab1, "Device accepted the command." );

            if( poll_err )
            {
                yy++;
                mvwprintw( main_window, yy++, tab1, "Unable to read sanitize log (error %d)", poll_err );
                if( san->error_msg[0] )
                    mvwprintw( main_window, yy++, tab1, "Error message: %s", san->error_msg );
            }
            else
            {
                mvwprintw( main_window, yy++, tab1, "Device status: %s", nwipe_gui_se_nvme_status_str( san ) );
                yy++;

                if( san->state == NWIPE_SE_NVME_STATE_IN_PROGRESS )
                {
                    mvwprintw( main_window,
                               yy++,
                               tab1,
                               "Progress: %d%% [0x%04x]",
                               san->progress_pct,
                               (unsigned) san->progress_raw );
                    nwipe_gui_se_nvme_progress_bar( main_window, yy++, tab1, 40, san->progress_pct );
                    yy++;

                    if( san->sanact == NVME_SANITIZE_SANACT_START_OVERWRITE && san->est_overwrite )
                        mvwprintw( main_window, yy++, tab1, "Est. Time (Overwrite) : %u seconds", san->est_overwrite );
                    if( san->sanact == NVME_SANITIZE_SANACT_START_BLOCK_ERASE && san->est_block_erase )
                        mvwprintw(
                            main_window, yy++, tab1, "Est. Time (Block Erase): %u seconds", san->est_block_erase );
                    if( san->sanact == NVME_SANITIZE_SANACT_START_CRYPTO_ERASE && san->est_crypto_erase )
                        mvwprintw(
                            main_window, yy++, tab1, "Est. Time (Crypto Erase): %u seconds", san->est_crypto_erase );
                }
            }

            yy++;
            if( poll_err != -ENODEV && poll_err != -ENXIO )
            {
                mvwprintw( main_window, yy++, tab1, "Do not panic if no progress is reported; some" );
                mvwprintw( main_window, yy++, tab1, "devices become unresponsive until completion." );
                mvwprintw( main_window, yy++, tab1, "Just keep waiting, it can take a long time..." );
                mvwprintw( main_window, yy++, tab1, "DO NOT RESTART SYSTEM AND NEVER CUT THE POWER" );
            }
            else /* Device is gone */
            {
                wattron( main_window, COLOR_PAIR( 9 ) );
                mvwprintw( main_window, yy++, tab1, "It seems that the device has disappeared." );
                mvwprintw( main_window, yy++, tab1, "Some devices reset upon completion of the sanitize." );
                mvwprintw( main_window, yy++, tab1, "CTRL+C if nothing happens within the next 10 minutes," );
                mvwprintw( main_window, yy++, tab1, "and restart Nwipe to investigate the sanitize status." );
                mvwprintw( main_window, yy++, tab1, "DO NOT CUT POWER UNTIL CERTAIN SANITIZE HAS FINISHED." );
                wattroff( main_window, COLOR_PAIR( 9 ) );
            }

            box( main_window, 0, 0 );
            nwipe_gui_title( main_window, nwipe_gui_se_nvme_title );
            wrefresh( main_window );
        }

        /* Finished? */
        if( !poll_err && san->state != NWIPE_SE_NVME_STATE_IN_PROGRESS )
            break;

        /* Wait 5 secs (or 30 secs on error), monitoring is intentionally not interruptible */
        for( int tick = 0; tick < ( !poll_err ? 20 : 120 ) && terminate_signal != 1; tick++ )
        {
            timeout( 250 );
            keystroke = getch();
            timeout( -1 );

            if( gui_blank == 1 && keystroke > 0x0a && keystroke < 0x7e ) /* Wake up screen */
            {
                tft_saver = 0;
                nwipe_init_pairs();
                nwipe_gui_create_all_windows_on_terminal_resize( 1, ftr_progress_1, ftr_progress_2 );

                /* Show screen */
                gui_blank = 0;

                /* Set background */
                wbkgdset( stdscr, COLOR_PAIR( 1 ) );
                wclear( stdscr );

                /* Unhide panels */
                show_panel( header_panel );
                show_panel( footer_panel );
                show_panel( stats_panel );
                show_panel( options_panel );
                show_panel( main_panel );

                /* Reprint the footer */
                werase( footer_window );
                nwipe_gui_amend_footer_window( ftr_progress_1, ftr_progress_2 );
                wnoutrefresh( footer_window );

                /* Update panels */
                update_panels();
                doupdate();

                /* Refresh immediately */
                goto redraw;
            }
            else if( keystroke > 0 )
            {
                switch( keystroke )
                {
#if 0 /* TODO: re-enable if monitoring should be interruptible */
                    case KEY_BACKSPACE:
                    case KEY_BREAK:
                    case 27: /* ESC */
                        user_aborted = 1;
                        break;
#endif
                    case 'b':
                    case 'B':
                        if( gui_blank == 0 && tft_saver != 1 ) /* normal -> saver */
                        {
                            /* Grey text on black background */
                            tft_saver = 1;
                            nwipe_init_pairs();
                            nwipe_gui_create_all_windows_on_terminal_resize( 1, ftr_progress_1, ftr_progress_2 );
                        }
                        else if( gui_blank == 0 && tft_saver == 1 ) /* saver -> blank */
                        {
                            tft_saver = 0;
                            gui_blank = 1;

                            hide_panel( header_panel );
                            hide_panel( footer_panel );
                            hide_panel( stats_panel );
                            hide_panel( options_panel );
                            hide_panel( main_panel );

                            wbkgdset( stdscr, COLOR_PAIR( 7 ) );
                            wclear( stdscr );

                            update_panels();
                            doupdate();
                        }

                        /* Refresh immediately */
                        goto redraw;

                    case 'f':
                        /* The f key is only meaningful for ShredOS, it toggles the fontsize */
                        if( access( "/usr/bin/shredos_toggle_font_size.sh", F_OK ) == 0 )
                        {
                            if( system( "/usr/bin/shredos_toggle_font_size.sh > /dev/null 2>&1" ) == 0 )
                            {
                                nwipe_log( NWIPE_LOG_INFO, "Toggle font size" );
                            }
                        }

                        /* Refresh immediately */
                        goto redraw;

                    case KEY_RESIZE:
                        /* Refresh immediately */
                        goto redraw;
                }

                if( user_aborted )
                    break;
            }
        }

        if( user_aborted )
            break;

    } while( terminate_signal != 1 );

    if( terminate_signal == 1 )
    {
        user_aborted = 1;
    }

    /* Record end time and duration once, when the erase has finished. */
    calculate_duration_string( ctx );

    const char* ftr_results = ( !user_aborted && san->destructive_sanact )
        ? "Erase finished - press enter to create pdfs & return."
        : "Enter=Return";
    const char* result_status_str = nwipe_gui_se_nvme_status_str( san );
    int logged = 0;

    if( gui_blank || tft_saver ) /* Restore screen for result */
    {
        tft_saver = 0;
        nwipe_init_pairs();
        nwipe_gui_create_all_windows_on_terminal_resize( 1, ftr_results, "" );

        /* Show screen */
        gui_blank = 0;

        /* Set background */
        wbkgdset( stdscr, COLOR_PAIR( 1 ) );
        wclear( stdscr );

        /* Unhide panels */
        show_panel( header_panel );
        show_panel( footer_panel );
        show_panel( stats_panel );
        show_panel( options_panel );
        show_panel( main_panel );

        /* Reprint the footer */
        werase( footer_window );
        nwipe_gui_amend_footer_window( ftr_results, "" );
        wnoutrefresh( footer_window );

        /* Update panels */
        update_panels();
        doupdate();
    }

    werase( footer_window );
    nwipe_gui_amend_footer_window( ftr_results, "" );
    wrefresh( footer_window );

    do
    {
        int yy = 2;
        int keystroke;
        const int tab1 = 2;

        werase( main_window );
        nwipe_gui_create_all_windows_on_terminal_resize( 0, ftr_results, "" );

        nwipe_gui_se_nvme_print_device( ctx, san, main_window, &yy, tab1, &san->sanact );
        yy++;

        if( user_aborted )
        {
            mvwprintw( main_window, yy++, tab1, "You stopped monitoring. But the started action" );
            mvwprintw( main_window, yy++, tab1, "is possibly still running on the device itself." );
            yy++;
            mvwprintw( main_window, yy++, tab1, "Last reported progress: %d%%", san->progress_pct );
            yy++;
            mvwprintw( main_window, yy++, tab1, "Do not restart or cut the power until complete." );
        }
        else if( san->state == NWIPE_SE_NVME_STATE_SUCCESS )
        {
            mvwprintw( main_window, yy++, tab1, "Action completed with success." );
            mvwprintw( main_window, yy++, tab1, "Device status: %s", result_status_str );

            ctx->secure_erase_status = NWIPE_SECURE_ERASE_STATUS_SUCCESS;

            if( !logged )
            {
                nwipe_log( NWIPE_LOG_INFO,
                           "%s: SANITIZE action '%s' was successful.",
                           san->ctrl_path,
                           nwipe_gui_se_nvme_action_str( san->sanact ) );
                logged = 1;
            }
        }
        else if( san->state == NWIPE_SE_NVME_STATE_FAILURE )
        {
            mvwprintw( main_window, yy++, tab1, "Action failed with errors." );
            mvwprintw( main_window, yy++, tab1, "Device status: %s", result_status_str );
            yy++;
            mvwprintw( main_window, yy++, tab1, "Use 'Exit Failure Mode' to clear a failure state." );

            ctx->secure_erase_status = NWIPE_SECURE_ERASE_STATUS_FAILURE;

            if( !logged )
            {
                nwipe_log( NWIPE_LOG_ERROR,
                           "%s: SANITIZE action '%s' has failed.",
                           san->ctrl_path,
                           nwipe_gui_se_nvme_action_str( san->sanact ) );
                logged = 1;
            }
        }
        else
        {
            mvwprintw( main_window, yy++, tab1, "Action completed." );
            mvwprintw( main_window, yy++, tab1, "The device did not return a success or failure." );
            mvwprintw( main_window, yy++, tab1, "Device status: %s", result_status_str );

            ctx->secure_erase_status = NWIPE_SECURE_ERASE_STATUS_SUCCESS;

            if( !logged )
            {
                nwipe_log( NWIPE_LOG_INFO,
                           "%s: SANITIZE action '%s' has completed.",
                           san->ctrl_path,
                           nwipe_gui_se_nvme_action_str( san->sanact ) );
                logged = 1;
            }
        }

        yy++;
        if( !user_aborted && san->destructive_sanact )
            mvwprintw( main_window, yy++, tab1, "Don't forget to follow up with a regular wipe." );
        mvwprintw( main_window, yy++, tab1, "Press Enter to leave this screen..." );

        box( main_window, 0, 0 );
        nwipe_gui_title( main_window, nwipe_gui_se_nvme_title );
        wrefresh( main_window );

        timeout( 250 );
        keystroke = getch();
        timeout( -1 );

        switch( keystroke )
        {
            case KEY_ENTER:
            case 10:
            case KEY_BACKSPACE:
            case KEY_BREAK:
            case 27: /* ESC */
                if( !user_aborted && san->destructive_sanact ) /* PDFs are only created for destructive methods */
                {
                    ctx->secure_erase_orchestration = NWIPE_SECURE_ERASE_ORCHESTRATION_STANDALONE;
                    create_single_disc_pdf( global_nwipe_thread_data_ptr, ctx );
                    ctx->secure_erase_orchestration = NWIPE_SECURE_ERASE_ORCHESTRATION_UNKNOWN; /* Reset */
                }
                return;
        }
    } while( terminate_signal != 1 );
} /* nwipe_gui_se_nvme_monitor */

static int nwipe_gui_se_nvme_prompt_in_progress( nwipe_context_t* ctx, nwipe_se_nvme_ctx* san )
{
    const char* ftr = "M=Monitor ESC=Cancel";

    werase( footer_window );
    nwipe_gui_amend_footer_window( ftr, "" );
    wrefresh( footer_window );

    do
    {
        int yy = 2;
        int keystroke;
        const int tab1 = 2;

        werase( main_window );
        nwipe_gui_create_all_windows_on_terminal_resize( 0, ftr, "" );

        nwipe_gui_se_nvme_print_device( ctx, san, main_window, &yy, tab1, &san->sanact );
        yy++;

        mvwprintw( main_window, yy++, tab1, "An action is already RUNNING on this device!" );
        yy++;

        mvwprintw( main_window, yy++, tab1, "Last reported progress: %d%%", san->progress_pct );
        nwipe_gui_se_nvme_progress_bar( main_window, yy++, tab1, 40, san->progress_pct );
        yy++;

        mvwprintw( main_window, yy++, tab1, "Press M to monitor the running action," );
        mvwprintw( main_window, yy++, tab1, "or alternatively ESC to leave this screen..." );

        box( main_window, 0, 0 );
        nwipe_gui_title( main_window, nwipe_gui_se_nvme_title );
        wrefresh( main_window );

        timeout( 250 );
        keystroke = getch();
        timeout( -1 );

        switch( keystroke )
        {
            case 'm':
            case 'M':
                return 1;

            case KEY_BACKSPACE:
            case KEY_BREAK:
            case 27: /* ESC */
                return 0;
        }

    } while( terminate_signal != 1 );

    return 0;
} /* nwipe_gui_se_nvme_prompt_in_progress */

static void nwipe_gui_se_nvme_show_failed_state( nwipe_context_t* ctx, nwipe_se_nvme_ctx* san )
{
    const char* ftr = "Enter=Continue";

    werase( footer_window );
    nwipe_gui_amend_footer_window( ftr, "" );
    wrefresh( footer_window );

    do
    {
        int yy = 2;
        int keystroke;
        const int tab1 = 2;

        werase( main_window );
        nwipe_gui_create_all_windows_on_terminal_resize( 0, ftr, "" );

        nwipe_gui_se_nvme_print_device( ctx, san, main_window, &yy, tab1, &san->sanact );
        yy++;

        mvwprintw( main_window, yy++, tab1, "The most recent action has FAILED!" );
        mvwprintw( main_window, yy++, tab1, "Device status: %s", nwipe_gui_se_nvme_status_str( san ) );
        yy++;

        mvwprintw( main_window, yy++, tab1, "The device may be in sanitize-failed mode." );
        mvwprintw( main_window, yy++, tab1, "You can use 'Exit Failure Mode' from the next menu" );
        mvwprintw( main_window, yy++, tab1, "to clear this state before starting a new sanitize." );

        yy++;
        mvwprintw( main_window, yy++, tab1, "Press Enter to continue to the action menu..." );

        box( main_window, 0, 0 );
        nwipe_gui_title( main_window, nwipe_gui_se_nvme_title );
        wrefresh( main_window );

        timeout( 250 );
        keystroke = getch();
        timeout( -1 );

        switch( keystroke )
        {
            case KEY_ENTER:
            case 10:
            case KEY_BACKSPACE:
            case KEY_BREAK:
            case 27: /* ESC */
                return;
        }
    } while( terminate_signal != 1 );
} /* nwipe_gui_se_nvme_show_failed_state */

static int nwipe_gui_se_nvme_confirm( nwipe_context_t* ctx, nwipe_se_nvme_ctx* san )
{
    const char* ftr = "E=Execute ESC=Cancel";

    werase( footer_window );
    nwipe_gui_amend_footer_window( ftr, "" );
    wrefresh( footer_window );

    do
    {
        int yy = 2;
        int keystroke;
        const int tab1 = 2;

        werase( main_window );
        nwipe_gui_create_all_windows_on_terminal_resize( 0, ftr, "" );

        nwipe_gui_se_nvme_print_device( ctx, san, main_window, &yy, tab1, &san->planned_sanact );
        yy++;

        if( san->planned_sanact == NVME_SANITIZE_SANACT_START_OVERWRITE )
        {
            mvwprintw( main_window, yy++, tab1, "  Passes : %d", san->owpass + 1 );
            mvwprintw( main_window, yy++, tab1, "  Pattern: 0x%08X", san->ovrpat );
            mvwprintw( main_window, yy++, tab1, "  Invert : %s", san->oipbp ? "Yes" : "No" );
            yy++;
        }

        if( san->ns_count > 0 )
        {
            mvwprintw( main_window, yy++, tab1, "Namespaces associated with this controller:" );
            for( int i = 0; i < san->ns_count; i++ )
            {
                mvwprintw( main_window, yy++, tab1, "  /dev/%s", san->ns_names[i] );
            }
            yy++;
        }

        if( san->destructive_sanact )
        {
            mvwprintw( main_window, yy++, tab1, "WARNING: ALL of the ABOVE DEVICES will be ERASED!" );
            yy++;
        }

        mvwprintw( main_window, yy++, tab1, "Beware that this is the FINAL CONFIRMATION screen." );
        mvwprintw( main_window, yy++, tab1, "Press 'e' to execute now or ESC to cancel instead..." );

        box( main_window, 0, 0 );
        nwipe_gui_title( main_window, nwipe_gui_se_nvme_title );
        wrefresh( main_window );

        timeout( 250 );
        keystroke = getch();
        timeout( -1 );

        switch( keystroke )
        {
            case 'e':
            case 'E':
                wattron( footer_window, COLOR_PAIR( 9 ) );
                nwipe_gui_amend_footer_window( "Executing... some devices may block here until completion.",
                                               "Do not interrupt or power off, beware it can be a long wait..." );
                wattroff( footer_window, COLOR_PAIR( 9 ) );
                doupdate();
                return 1;

            case 27:
            case KEY_BACKSPACE:
            case KEY_BREAK:
                return 0;
        }

    } while( terminate_signal != 1 );

    return 0;
} /* nwipe_gui_se_nvme_confirm */

/* Public entry-point for NVMe Sanitize GUI */
void nwipe_gui_se_nvme_sanitize( nwipe_context_t* ctx, nwipe_se_nvme_ctx* san )
{
    /* Open the NVMe controller */
    if( nwipe_se_nvme_open( san ) != 0 )
    {
        nwipe_gui_se_nvme_show_error( ctx, san, "Failed to open NVMe controller.", san->error_msg );
        return;
    }

    /* Get the current status first so we can decide the entry point */
    if( nwipe_se_nvme_poll( san ) != 0 )
    {
        nwipe_gui_se_nvme_show_error( ctx, san, "Failed to read the sanitize log page.", san->error_msg );
        nwipe_se_nvme_close( san );
        return;
    }

    /* If a sanitize is in progress, offer to monitor its progress */
    if( san->state == NWIPE_SE_NVME_STATE_IN_PROGRESS )
    {
        if( nwipe_gui_se_nvme_prompt_in_progress( ctx, san ) )
        {
            /* Set the context status so a previous one does not leak */
            ctx->secure_erase_status = NWIPE_SECURE_ERASE_STATUS_IN_PROGRESS;

            /* Inform the device context of the running method */
            nwipe_gui_se_nvme_set_context_method( ctx, san->sanact );

            /* User wanted to monitor its progress */
            nwipe_gui_se_nvme_monitor( ctx, san );
        }
        nwipe_se_nvme_close( san );
        return;
    }

    /* If in failure state, show information on how to clear it */
    if( san->state == NWIPE_SE_NVME_STATE_FAILURE )
    {
        nwipe_gui_se_nvme_show_failed_state( ctx, san );
    }

    /* Now let the user select a sanitize action */
    if( !nwipe_gui_se_nvme_select_action( ctx, san ) )
    {
        /* User wanted to cancel */
        nwipe_se_nvme_close( san );
        return;
    }

    /* If it's the overwrite method, show the overwrite options */
    if( san->planned_sanact == NVME_SANITIZE_SANACT_START_OVERWRITE )
    {
        if( !nwipe_gui_se_nvme_overwrite_opts( ctx, san ) )
        {
            /* User wanted to cancel */
            nwipe_se_nvme_close( san );
            return;
        }
    }

    /* Final confirmation screen before sanitize operation */
    if( !nwipe_gui_se_nvme_confirm( ctx, san ) )
    {
        /* User wanted to cancel */
        nwipe_se_nvme_close( san );
        return;
    }

    /* Sanitize the device now */
    if( nwipe_se_nvme_sanitize( san ) != 0 )
    {
        nwipe_gui_se_nvme_show_error( ctx, san, "Sanitize command was rejected by device.", san->error_msg );
        nwipe_se_nvme_close( san );
        return;
    }

    /* Set the context status so a previous one does not leak */
    ctx->secure_erase_status = NWIPE_SECURE_ERASE_STATUS_IN_PROGRESS;

    /* Inform the device context of the chosen method */
    nwipe_gui_se_nvme_set_context_method( ctx, san->planned_sanact );

    /* Monitor the results */
    nwipe_gui_se_nvme_monitor( ctx, san );

    nwipe_se_nvme_close( san );
} /* nwipe_gui_se_nvme_sanitize */

#endif /* HAVE_LIBNVME */
