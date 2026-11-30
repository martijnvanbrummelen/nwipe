/*
 *  context.h: The internal state representation of nwipe.
 *
 *  Copyright Darik Horn <dajhorn-dban@vanadac.com>.
 *
 *  Modifications to original dwipe Copyright Andy Beverley <andy@andybev.com>
 *
 *  This program is free software; you can redistribute it and/or modify it under
 *  the terms of the GNU General Public License as published by the Free Software
 *  Foundation, version 2.
 *
 *  This program is distributed in the hope that it will be useful, but WITHOUT
 *  ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 *  FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 *  details.
 *
 *  You should have received a copy of the GNU General Public License along with
 *  this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 *
 */

#ifndef CONTEXT_H_
#define CONTEXT_H_

#include "nwipe.h"
#include "prng.h"
#ifndef __HDDTEMP_H__
#include "hddtemp_scsi/hddtemp.h"
#endif /* __HDDTEMP_H__ */

typedef enum nwipe_device_t_ {
    NWIPE_DEVICE_UNKNOWN = 0,  // Unknown device.
    NWIPE_DEVICE_IDE,
    NWIPE_DEVICE_SCSI,
    NWIPE_DEVICE_COMPAQ,  // Unimplemented.
    NWIPE_DEVICE_USB,
    NWIPE_DEVICE_IEEE1394,  // Unimplemented.
    NWIPE_DEVICE_ATA,
    NWIPE_DEVICE_NVME,
    NWIPE_DEVICE_VIRT,
    NWIPE_DEVICE_SAS,
    NWIPE_DEVICE_MMC
} nwipe_device_t;

typedef enum nwipe_pass_t_ {
    NWIPE_PASS_NONE = 0,  // Not running.
    NWIPE_PASS_WRITE,  // Writing patterns to the device.
    NWIPE_PASS_VERIFY,  // Verifying a pass.
    NWIPE_PASS_FINAL_BLANK,  // Filling the device with zeros.
    NWIPE_PASS_FINAL_OPS2  // Special case for nwipe_ops2.
} nwipe_pass_t;

typedef enum nwipe_select_t_ {
    NWIPE_SELECT_NONE = 0,  // Unused.
    NWIPE_SELECT_TRUE,  // Wipe this device.
    NWIPE_SELECT_TRUE_PARENT,  // A parent of this device has been selected, so the wipe is implied.
    NWIPE_SELECT_FALSE,  // Do not wipe this device.
    NWIPE_SELECT_FALSE_CHILD,  // A child of this device has been selected, so we can't wipe this device.
    NWIPE_SELECT_DISABLED,  // We cannot wipe this device for technical reasons (do not allow selection).
    NWIPE_SELECT_DISABLED_BUSY,  // The device is in use and --force is not set (do not allow selection).
} nwipe_select_t;

/* I/O mode for data path: auto, direct, or cached. */
typedef enum {
    NWIPE_IO_MODE_AUTO = 0, /* Try O_DIRECT, fall back to cached I/O if not supported. */
    NWIPE_IO_MODE_DIRECT, /* Force O_DIRECT, fail if not supported. */
    NWIPE_IO_MODE_CACHED /* Force cached I/O, never attempt O_DIRECT. */
} nwipe_io_mode_t;

typedef enum {
    NWIPE_SECURE_ERASE_TYPE_UNKNOWN = 0,
    NWIPE_SECURE_ERASE_TYPE_ATA, /* ATA */
    NWIPE_SECURE_ERASE_TYPE_NVME /* NVMe */
} nwipe_secure_erase_type_t;

typedef enum {
    NWIPE_SECURE_ERASE_STATUS_UNKNOWN = 0,
    NWIPE_SECURE_ERASE_STATUS_IN_PROGRESS, /* Secure erase in progress */
    NWIPE_SECURE_ERASE_STATUS_SUCCESS, /* Secure erase was successful */
    NWIPE_SECURE_ERASE_STATUS_FAILURE /* Secure erase has failed */
} nwipe_secure_erase_status_t;

typedef enum {
    NWIPE_SECURE_ERASE_ORCHESTRATION_UNKNOWN = 0,
    NWIPE_SECURE_ERASE_ORCHESTRATION_STANDALONE, /* Only manual secure erase */
    NWIPE_SECURE_ERASE_ORCHESTRATION_PRE_CHAINED, /* precedes traditional wipe, i.e part of a method */
    NWIPE_SECURE_ERASE_ORCHESTRATION_POST_CHAINED /* follows a traditional wipe, i.e part of a method */
} nwipe_secure_erase_orchestration_t;

/* Keep this list applicable for both ATA and NVMe */
typedef enum {
    NWIPE_SECURE_ERASE_METHOD_UNKNOWN = 0,
    NWIPE_SECURE_ERASE_METHOD_BLOCK, /* Block Erase */
    NWIPE_SECURE_ERASE_METHOD_CRYPTO, /* Crypto Erase */
    NWIPE_SECURE_ERASE_METHOD_OVERWRITE /* Pattern Overwrite */
} nwipe_secure_erase_method_t;

/* I/O direction for data path. */
typedef enum {
    NWIPE_IO_DIRECTION_FORWARD = 0, /* Start -> End */
    NWIPE_IO_DIRECTION_REVERSE, /* End -> Start */
    NWIPE_IO_DIRECTION_SCATTER /* Random Order */
} nwipe_io_direction_t;

#define NWIPE_KNOB_SPEEDRING_SIZE 300
#define NWIPE_KNOB_SPEEDRING_GRANULARITY 1

typedef struct nwipe_speedring_t_
{
    u64 bytes[NWIPE_KNOB_SPEEDRING_SIZE];
    u64 bytestotal;
    u64 byteslast;
    time_t times[NWIPE_KNOB_SPEEDRING_SIZE];
    time_t timestotal;
    time_t timeslast;
    u32 position;
} nwipe_speedring_t;

#define NWIPE_DEVICE_LABEL_LENGTH 200
#define NWIPE_DEVICE_SIZE_TXT_LENGTH 8

// Arbitrary length, so far most paths don't exceed about 25 characters
#define MAX_HWMON_PATH_LENGTH 100

// 20 characters for serial number plus null Byte
#define NWIPE_SERIALNUMBER_LENGTH 20

// UUID size
#define UUID_SIZE 40

// Device name max size including /dev/ path
#define DEVICE_NAME_MAX_SIZE 100

#define NWIPE_DEVICE_SYSFS_PATH_LENGTH 512

#define DMIDECODE_RESULT_LENGTH 64

#define NUMBER_DMI_OBJECTS 21

typedef struct nwipe_context_t_
{
    /*
     * Device fields
     */
    int device_busy;  // If libparted considers the device busy/mounted (0 = no, 1 = yes)
    int device_sector_size;  // The logical sector size reported by the device
    int device_phys_sector_size;  // The physical sector size reported by the device
    size_t device_io_block_size;  // The block size for both cached and direct I/O
    size_t device_io_block_alignment;  // The alignment for the I/O block size
    size_t device_io_buffer_alignment;  // The alignment for allocated I/O buffers
    int device_bus;  // The device bus number.
    int device_fd;  // The file descriptor of the device file being wiped.
    int device_host;  // The host number.
    struct hd_driveid device_id;  // The WIN_IDENTIFY data for IDE drives.
    int device_lun;  // The device logical unit number.
    int device_major;  // The major device number.
    int device_minor;  // The minor device number.
    int device_part;  // The device partition or slice number.
    char* device_name;  // The device file name.
    char device_name_without_path[DEVICE_NAME_MAX_SIZE];
    char gui_device_name[DEVICE_NAME_MAX_SIZE];
    char device_sysfs_path[NWIPE_DEVICE_SYSFS_PATH_LENGTH];  // sysfs path for topology view
    char device_name_terse[DEVICE_NAME_MAX_SIZE];
    unsigned long long device_size;  // The device size in bytes.
    u64 device_size_in_sectors;  // The device size in number of logical sectors, this may be 512 or 4096 sectors
    u64 device_size_in_512byte_sectors;  // The device size in number of 512byte sectors, irrespective of logical sector
                                         // size reported by libata
    unsigned long long bytes_erased;  // Irrespective of pass, this how much of the drive has been erased, CANNOT be
                                      // greater than device_size.
    char* device_size_text;  // The device size in a more (human)readable format.
    char device_size_txt[NWIPE_DEVICE_SIZE_TXT_LENGTH];  // The device size in a more (human)readable format.
    char* device_model;  // The model of the device.
    char device_label[NWIPE_DEVICE_LABEL_LENGTH];  // The label (name, model, size and serial) of the device.
    struct stat device_stat;  // The device file state from fstat().
    nwipe_device_t device_type;  // Indicates an IDE, SCSI, or Compaq SMART device in enumerated form (int)
    char device_type_str[14];  // Indicates an IDE, SCSI, USB etc as per nwipe_device_t but in ascii
    int device_is_ssd;  // 0 = no SSD, 1 = is a SSD
    char device_serial_no[NWIPE_SERIALNUMBER_LENGTH
                          + 1];  // Serial number(processed, 20 characters plus null termination) of the device.
    char device_UUID[UUID_SIZE];  // Only populated with the UUID if device is a partition
    int device_target;  // The device target.

    u64 eta;  // The estimated number of seconds until method completion.
    int pass_count;  // The number of passes performed by the working wipe method.
    u64 pass_done;  // The number of bytes that have already been i/o'd in this pass.
    u64 pass_errors;  // The number of errors across all passes.
    u64 pass_size;  // The total number of i/o bytes across all passes.
    nwipe_pass_t pass_type;  // The type of the current working pass.
    int pass_working;  // The current working pass.
    nwipe_prng_t* prng;  // The PRNG implementation.
    nwipe_entropy_t prng_seed;  // The random data that is used to seed the PRNG.
    void* prng_state;  // The private internal state of the PRNG.
    int result;  // The process return value.
    int round_count;  // The number of rounds requested by the user for the working wipe method.
    u64 round_done;  // The number of bytes that have already been i/o'd.
    u64 round_errors;  // The number of errors across all rounds.
    u64 round_size;  // The total number of i/o bytes across all rounds.
    double round_percent;  // The percentage complete across all rounds.
    int round_working;  // The current working round.
    nwipe_select_t select;  // Indicates whether this device should be wiped.
    int signal;  // Set when the child is killed by a signal.
    nwipe_speedring_t speedring;  // Ring buffer for computing the rolling throughput average.
    short sync_status;  // A flag to indicate when the method is syncing.
    short retry_status;  // A flag to indicate when the method is retrying.
    pthread_t thread;  // The ID of the thread.
    u64 throughput;  // Average throughput in bytes per second.
    char throughput_txt[13];  // Human readable throughput.
    double throughput_instantaneous;  // throughput as measured over a few seconds
    u64 verify_errors;  // The number of verification errors across all passes.
    int templ_has_hwmon_data;  // 0 = no hwmon data available, 1 = hwmon data available
    int templ_has_scsitemp_data;  // 0 = no scsitemp data available, 1 = scsitemp data available
    char temp1_path[MAX_HWMON_PATH_LENGTH];  // path to temperature variables /sys/class/hwmon/hwmonX/ etc.
    int temp1_crit;  // Critical high drive temperature, 1000000=unitialised, millidegree celsius.
    int temp1_highest;  // Historical highest temperature reached, 1000000=unitialised, millidegree celsius.
    int temp1_input;  // drive temperature, -1=unitialised. 1000000=unitialised, millidegree celsius.
    int temp1_lcrit;  // Critical low drive temperature, 1000000=unitialised, millidegree celsius.
    int temp1_lowest;  // Historically lowest temperature, 1000000=unitialised, millidegree celsius.
    int temp1_max;  // Maximum allowed temperature, 1000000=unitialised, millidegree celsius.
    int temp1_min;  // Minimum allowed temperature, 1000000=unitialised, millidegree celsius.
    int temp1_monitored_wipe_max;
    int temp1_monitored_wipe_min;
    int temp1_monitored_wipe_avg;
    int temp1_flash_rate;  // number relates to one tenth of a second, so 2 means a flash on and off = 0.4s
    int temp1_flash_rate_counter;  // used by the gui for timing the flash rate
    int temp1_flash_rate_status;  // 0=blank 1=visible
    time_t temp1_time;  // When temperature was last checked, NWIPE_ELAPSED_CLOCK seconds (0 = never checked)
    struct disk* templ_disk;  // Pointer to disk structure for hddtemp SCSI routines
    int wipe_status;  // Wipe finished = 0, wipe in progress = 1, wipe yet to start = -1.
    char wipe_status_txt[10];  // ERASED, FAILED, ABORTED, INSANITY
    int spinner_idx;  // Index into the spinner character array
    char spinner_character[1];  // The current spinner character
    //
    // Keep for legacy date/time stamps
    time_t start_time;  // Start date/time of wipe (wall clock), for display/certificate only, NOT for intervals.
                        // If the system clock was changed during the wipe, nwipe_finalise_times() replaces it
                        // with end_time minus the elapsed time (from NWIPE_ELAPSED_CLOCK) and logs a warning.
    int start_time_calculated;  // Indicator if the wall clock has changed and the start_time was calculated.
                                // 0 = No, 1 = Yes (from end_time minus exact_duration, see the comment above)
    time_t end_time;  // End date/time of wipe (wall clock), for display/certificate only, NOT for intervals
    //
    // NEW: High-resolution timing fields
    struct timespec start_clock;  // NWIPE_ELAPSED_CLOCK at start of wipe
    struct timespec end_clock;  // NWIPE_ELAPSED_CLOCK at end of wipe
    struct timespec start_wall;  // CLOCK_REALTIME at start of wipe (to detect clock changes)
    double exact_duration;  // Duration of the wipe in seconds with decimal precision
                            // from start_clock/end_clock (NWIPE_ELAPSED_CLOCK), to get
                            // seconds without precision we can just cast e.g. to u64.
    //
    char duration_str[36];  // The duration string in hh:mm:ss
    u64 fsyncdata_errors;  // The number of fsyncdata errors across all passes.
    u64 io_retries;  // The number of I/O retries across all passes.
    char PDF_filename[FILENAME_MAX];  // The filename of the PDF certificate/report.
    int HPA_status;  // 0 = No HPA found/disabled, 1 = HPA detected, 2 = Unknown, unable to checked,
                     // 3 = Not applicable to this device
    u64 HPA_reported_set;  // the 'HPA set' value reported hdparm -N, i.e the first value of n/n
    u64 HPA_reported_real;  // the 'HPA real' value reported hdparm -N, i.e the second value of n/n
    int DCO_status;  // 0 = No DCO found, 1 = DCO detected, 2 = Unknown, unable to checked
    u64 DCO_reported_real_max_sectors;  // real max sectors as reported by hdparm --dco-identify
    u64 DCO_reported_real_max_size;  // real max sectors in bytes
    u64 Calculated_real_max_size_in_bytes;  // This value is determined from all the possible variations for drives that
                                            // don't support DCO/HPA and those that do. Also drives that can't provide
                                            // HPA/DCO due to the chips they use (USB adapters)
    char DCO_reported_real_max_size_text[NWIPE_DEVICE_SIZE_TXT_LENGTH];  // real max size in human readable form i.e 1TB
    char Calculated_real_max_size_in_bytes_text[NWIPE_DEVICE_SIZE_TXT_LENGTH];  // calculated real max human readable
    u64 HPA_sectors;  // The size of the host protected area in sectors
    char HPA_size_text[NWIPE_DEVICE_SIZE_TXT_LENGTH];  // Human readable size bytes, KB, MB, GB ..
    int HPA_display_toggle_state;  // 0 or 1 Used to toggle between "[1TB] [ 33C]" and [HDA STATUS]
    time_t HPA_toggle_time;  // NWIPE_ELAPSED_CLOCK seconds; when e.g. 1 second has elapsed the display changes
    nwipe_io_mode_t io_mode;  // specific I/O method for a given drive, direct or cached.
    nwipe_io_direction_t io_direction;  // drive-specific I/O direction, forward/reverse or scatter.
    int test_use1;
    int test_use2;

    int secure_erase_supported;  // Secure Erase:
                                 // -2: Not probed/type not supported
                                 // -1: Device did not understand probe
                                 //  0: Confirmed not supported by device
                                 //  1: Confirmed to be supported by device
    nwipe_secure_erase_orchestration_t
        secure_erase_orchestration;  // Flag, used by the PDF report logic to determine
                                     // whether to show secure erase only on report (STANDALONE)
                                     // or whether the report includes traditional
                                     // pre or post wipes, verification and blanking (PRE_CHAINED/POST_CHAINED)
                                     // 0: undefined, not yet set
                                     // 1: secure erase, operating in manual STANDALONE
                                     // 2: secure erase, part of a method starting before everything else.(PRE_CHAINED)
                                     // 3: secure erase, part of a method starting after everything else. (POST_CHAINED)
    nwipe_secure_erase_type_t secure_erase_type; /* Secure Erase: ATA or NVMe */
    nwipe_secure_erase_method_t secure_erase_method; /* Secure Erase: Method */
    nwipe_secure_erase_status_t
        secure_erase_status;  // Beware status field is also updated for non-destructive methods,
                              // such as clearing an error condition or exiting media verification
                              // state. Check against the field secure_erase_method if you need to
                              // filter out non-destructive methods to derive secure erase success.
    void* secure_erase_context; /* Secure Erase: Pointer to context */

    /*
     * Identity contains the raw serial number of the drive
     * (where applicable), however, for use within nwipe use the
     * processed serial_no[21] string above. To access serial no. use
     * c[i]->serial_no) and not c[i]->identity.serial_no);
     */
    struct hd_driveid identity;
    float min_throughput[400];  // buckets for storing minimum speed of drive
    float max_throughput[400];  // buckets for storing maximum speed of drive
    float min_temp[400];  // buckets for storing minimum drive temperatures
    float max_temp[400];  // buckets for storing maximum drive temperatures
} nwipe_context_t;

/*
 * We use 2 data structs to pass data between threads.
 * The first contains any required values.
 * Values cannot form part of the second array below, hence the need for this.
 */
typedef struct
{
    int nwipe_enumerated;  // The number of devices available.
    int nwipe_selected;  // The number of devices being wiped.
    time_t maxeta;  // The estimated runtime of the slowest device.
    u64 throughput;  // Total throughput.
    u64 errors;  // The combined number of errors of all processes.
    u64 io_retries;  // The combined number of I/O retries of all processes.
    pthread_t* gui_thread;  // The ID of GUI thread.
    // Note, If you alter the dmidecode entries below you may also need
    // to update dmi_labels and dmi_result arrays in the function
    // pdf_add_text_host_info_page() in create_pdf.c
    char dmidecode_bios_version[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_bios_release_date[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_system_manufacturer[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_system_product_name[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_system_version[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_system_serial_number[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_system_uuid[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_baseboard_manufacturer[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_baseboard_product_name[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_baseboard_version[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_baseboard_serial_number[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_baseboard_asset_tag[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_chassis_manufacturer[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_chassis_type[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_chassis_version[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_chassis_serial_number[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_chassis_asset_tag[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_processor_family[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_processor_manufacturer[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_processor_version[DMIDECODE_RESULT_LENGTH];  // host info
    char dmidecode_processor_frequency[DMIDECODE_RESULT_LENGTH];  // host info
    unsigned char* logo_buffer;  // Pointer to an external logo for the PDFs, NULL if not
    size_t logo_len;  // length of logo buffer/logo image file
} nwipe_misc_thread_data_t;

/*
 * The second points to the first structure, as well as the structure of all the devices
 */
typedef struct
{
    nwipe_context_t** c;  // Pointer to the nwipe context structure.
    nwipe_misc_thread_data_t* nwipe_misc_thread_data;  // Pointer to the misc structure above.
} nwipe_thread_data_ptr_t;

#endif /* CONTEXT_H_ */
