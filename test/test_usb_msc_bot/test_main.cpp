// The Bulk-Only Transport of Recovery's USB disk (vendor/usb/Class/MSC/Src/usbd_msc_bot.c, with the SCSI
// layer beside it) when a command fails: the storage fails a write or a read inside the data stage, the
// device rejects a command at the command stage (an address past the volume, no medium, a command it does
// not serve), before and after a reset; and what a Bulk-In clear-halt is answered with. Expected behaviour:
// USB Mass Storage Class Bulk-Only Transport 1.0. 6.7.3: the device ends a transfer from the host early by
// stalling the Bulk-Out pipe; the host clears that pipe, then reads the status, and after a stall there
// clears Bulk-In and reads it again; the residue is the data not processed. 6.7.2: a transfer to the host
// ends early by a Bulk-In stall. 6.7.1: a command without data. 6.6.4: a command that failed gets the status
// Command Failed. 5.2: the status wrapper. 5.3.4: Reset Recovery (reset, Bulk-In, Bulk-Out). 6.6.1: a
// command wrapper that is not valid halts both pipes until a Reset Recovery.
//
// And when Recovery may detach the disk from a host in each of these states (DiskDetach, which
// UsbMassStorage::stop asks): the transport here is the real one, brought to the state by the bus.
#include "openosc/usb/disk_detach.hpp"
#include "usbd_msc.h"
#include <unity.h>
#include <cstring>

namespace {
constexpr uint8_t In = 0x81, Out = 0x01;
constexpr uint32_t Sector = MSC_MEDIA_PACKET; // One chunk of the data stage is one 4 KiB sector.
constexpr uint32_t Sectors = 3584;            // The 14 MiB volume.
constexpr uint32_t Tag = 0x11223344;

USBD_HandleTypeDef device;
USBD_MSC_BOT_HandleTypeDef msc;

struct Bus {
    unsigned outStalls, inStalls, statuses, commandArms, stored, sent; // stored: sectors; sent: bytes of data.
    uint32_t received;
    USBD_MSC_BOT_CSWTypeDef status;
} bus;
bool storageFails, mediumGone, writeProtected;

int8_t ok(uint8_t) { return 0; } // Initialized.
int8_t ready(uint8_t) { return mediumGone ? -1 : 0; }
int8_t protection(uint8_t) { return writeProtected ? -1 : 0; }
int8_t capacity(uint8_t, uint32_t *count, uint16_t *size) {
    *count = Sectors;
    *size = uint16_t(Sector);
    return 0;
}
int8_t read(uint8_t, uint8_t *, uint32_t, uint16_t) { return storageFails ? -1 : 0; }
int8_t write(uint8_t, uint8_t *, uint32_t, uint16_t count) {
    if (storageFails) return -1;
    bus.stored += count;
    return 0;
}
int8_t maxLun() { return 0; }
USBD_StorageTypeDef storage = {ok, capacity, ready, protection, read, write, maxLun, nullptr};

// A valid command wrapper in msc.cbw: `command` in a block of `commandLength` bytes, with `length` bytes of
// data to follow, to the host if `dataIn` (the direction bit).
void wrap(uint8_t command, uint8_t commandLength, uint32_t length, bool dataIn) {
    std::memset(&msc.cbw, 0, sizeof msc.cbw);
    msc.cbw.dSignature = USBD_BOT_CBW_SIGNATURE;
    msc.cbw.dTag = Tag;
    msc.cbw.dDataLength = length;
    msc.cbw.bmFlags = dataIn ? 0x80 : 0;
    msc.cbw.bCBLength = commandLength;
    msc.cbw.CB[0] = command;
}
// The wrapper in msc.cbw arrives from the host.
void arrive() {
    bus.received = USBD_BOT_CBW_LENGTH;
    MSC_BOT_DataOut(&device, Out);
}
// The host's WRITE(10), WRITE(12) or READ(10) of `sectors` sectors from sector `first` arrives in its command
// wrapper. The 12-byte command has its sector count four bytes long, in bytes 6 to 9.
void begin(uint8_t command, uint32_t sectors, uint32_t first) {
    const bool twelve = command == SCSI_WRITE12;
    wrap(command, twelve ? 12 : 10, sectors * Sector, command == SCSI_READ10);
    msc.cbw.CB[2] = uint8_t(first >> 24);
    msc.cbw.CB[3] = uint8_t(first >> 16);
    msc.cbw.CB[4] = uint8_t(first >> 8);
    msc.cbw.CB[5] = uint8_t(first);
    msc.cbw.CB[twelve ? 9 : 8] = uint8_t(sectors);
    arrive();
}
void beginWrite(uint32_t sectors, uint32_t first = 0) { begin(SCSI_WRITE10, sectors, first); }
void beginRead(uint32_t sectors, uint32_t first) { begin(SCSI_READ10, sectors, first); }
// A command wrapper that is not valid (no signature), with data announced.
void beginInvalid() {
    std::memset(&msc.cbw, 0, sizeof msc.cbw);
    msc.cbw.dDataLength = Sector;
    arrive();
}
// A valid wrapper with a command the SCSI layer does not serve: ATA PASS-THROUGH(16), 85h, which the disk
// health tools of a host send.
void beginUnserved(uint32_t length, bool dataIn) {
    wrap(0x85, 16, length, dataIn);
    arrive();
}
void chunk(uint32_t bytes, bool stored) {
    bus.received = bytes;
    storageFails = !stored;
    MSC_BOT_DataOut(&device, Out);
}
// The host's CLEAR_FEATURE(ENDPOINT_HALT), as the class's setup handler passes it on.
void clearHalt(uint8_t endpoint) { MSC_BOT_CplClrFeature(&device, endpoint); }
void statusDelivered() { MSC_BOT_DataIn(&device, In); }
// A chunk of a READ's data reached the host; the storage reads the next one, or fails to.
void dataDelivered(bool nextRead) {
    storageFails = !nextRead;
    MSC_BOT_DataIn(&device, In);
}
// Two of three sectors stay unwritten: the second chunk fails with the third still to come.
void failSecondOfThree() {
    beginWrite(3);
    chunk(Sector, true);
    chunk(Sector, false);
}
void assertStatus(uint8_t result, uint32_t residue) {
    TEST_ASSERT_EQUAL_HEX32(USBD_BOT_CSW_SIGNATURE, bus.status.dSignature);
    TEST_ASSERT_EQUAL_HEX32(Tag, bus.status.dTag);
    TEST_ASSERT_EQUAL_UINT32(residue, bus.status.dDataResidue);
    TEST_ASSERT_EQUAL_UINT8(result, bus.status.bStatus);
}
// The rest of the host's Reset Recovery after its Bulk-Only Mass Storage Reset (5.3.4): Bulk-In, then Bulk-Out.
void resetRecovery() {
    MSC_BOT_Reset(&device);
    clearHalt(In);
    clearHalt(Out);
}
// The status of a rejected command is on its way to the host: the next command is received only once it is
// delivered, as after a failed write.
void assertNextCommandFollowsTheStatus(const Bus &before) {
    TEST_ASSERT_EQUAL_UINT(before.commandArms, bus.commandArms);
    statusDelivered();
    TEST_ASSERT_EQUAL_UINT(before.commandArms + 1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
}
// A WRITE the device rejects at the command: one sector past the volume's end, or any sector when the test
// took the medium away or protected it (6.7.3, case 9: the host expects to send data, the device takes
// none). The device ends the transfer by halting Bulk-Out; the host clears it and asks for the status,
// finds Bulk-In halted, clears that and reads the status: failed, with the whole length as the residue.
void assertRejectedWriteIsAnswered(uint8_t command = SCSI_WRITE10, uint32_t first = Sectors) {
    const Bus before = bus;
    begin(command, 1, first);
    TEST_ASSERT_EQUAL_UINT(before.outStalls + 1, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(before.inStalls + 1, bus.inStalls);
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(before.statuses, bus.statuses);
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(before.statuses + 1, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, Sector);
    assertNextCommandFollowsTheStatus(before);
    TEST_ASSERT_EQUAL_UINT(before.stored, bus.stored);
}
// A command the device does not serve is a command that failed (6.6.4: the status is Command Failed), not a
// wrapper that is not valid. The host gets its status as for any failed command (6.7.1 to 6.7.3: it clears a
// halted Bulk-Out, asks for the status, and if Bulk-In is halted clears it and asks again), with all of
// the announced length as the residue, and its next command is served.
void assertUnservedCommandFails(uint32_t length, bool dataIn) {
    const Bus before = bus;
    beginUnserved(length, dataIn);
    TEST_ASSERT_EQUAL_UINT(before.outStalls + (length && !dataIn ? 1 : 0), bus.outStalls); // Its data must not come.
    if (bus.outStalls > before.outStalls) clearHalt(Out);
    if (bus.statuses == before.statuses && bus.inStalls > before.inStalls) clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(before.statuses + 1, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, length);
    assertNextCommandFollowsTheStatus(before);
    beginWrite(1);
    chunk(Sector, true);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
}
// A READ the device rejects at the command, one sector past the volume's end (6.7.2, case 4: the host
// expects data, the device sends none). The device halts Bulk-In; the host clears it and reads the status:
// failed, with the whole length as the residue. Bulk-Out is not touched.
void assertRejectedReadIsAnswered() {
    const Bus before = bus;
    beginRead(1, Sectors);
    TEST_ASSERT_EQUAL_UINT(before.outStalls, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(before.inStalls + 1, bus.inStalls);
    TEST_ASSERT_EQUAL_UINT(before.statuses, bus.statuses);
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(before.statuses + 1, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, Sector);
    assertNextCommandFollowsTheStatus(before);
}
}

extern "C" {
uint8_t MSCInEpAdd = In;
uint8_t MSCOutEpAdd = Out;
int recovery_usb_sync(uint8_t) { return 0; }

USBD_StatusTypeDef USBD_LL_StallEP(USBD_HandleTypeDef *, uint8_t endpoint) {
    ++(endpoint == Out ? bus.outStalls : bus.inStalls);
    return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_ClearStallEP(USBD_HandleTypeDef *, uint8_t) { return USBD_OK; }
USBD_StatusTypeDef USBD_LL_FlushEP(USBD_HandleTypeDef *, uint8_t) { return USBD_OK; }
USBD_StatusTypeDef USBD_LL_Transmit(USBD_HandleTypeDef *, uint8_t endpoint, uint8_t *data, uint32_t size) {
    if (endpoint == In && size == USBD_BOT_CSW_LENGTH) {
        ++bus.statuses;
        std::memcpy(&bus.status, data, size);
    } else if (endpoint == In) {
        bus.sent += size;
    }
    return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_PrepareReceive(USBD_HandleTypeDef *, uint8_t endpoint, uint8_t *data, uint32_t size) {
    if (endpoint == Out && data == reinterpret_cast<uint8_t *>(&msc.cbw) && size == USBD_BOT_CBW_LENGTH)
        ++bus.commandArms;
    return USBD_OK;
}
uint32_t USBD_LL_GetRxDataSize(USBD_HandleTypeDef *, uint8_t) { return bus.received; }
}

void setUp() {
    std::memset(&device, 0, sizeof device);
    std::memset(&msc, 0, sizeof msc);
    bus = {};
    storageFails = mediumGone = writeProtected = false;
    device.pClassDataCmsit[0] = &msc;
    device.pUserData[0] = &storage;
    msc.scsi_blk_nbr = Sectors;
    msc.scsi_blk_size = uint16_t(Sector);
}
void tearDown() {}

void test_a_failed_chunk_with_data_still_to_come_halts_bulk_out() {
    failSecondOfThree();
    TEST_ASSERT_EQUAL_UINT(1, bus.stored);
    TEST_ASSERT_EQUAL_UINT(1, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.inStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);    // The host is still in its data stage.
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms); // Its data must not be read as the next command.
}
void test_the_status_waits_for_the_bulk_out_halt_to_be_cleared() {
    failSecondOfThree();
    clearHalt(In); // Not the pipe that was halted.
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, 2 * Sector);
}
void test_the_next_command_is_received_only_after_the_failed_status() {
    failSecondOfThree();
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms);
    statusDelivered();
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
    TEST_ASSERT_EQUAL_UINT(1, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
}
void test_the_write_after_a_failed_one_is_served() {
    failSecondOfThree();
    clearHalt(Out);
    statusDelivered();
    beginWrite(1);
    chunk(Sector, true);
    TEST_ASSERT_EQUAL_UINT(2, bus.stored);
    TEST_ASSERT_EQUAL_UINT(2, bus.statuses);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
    TEST_ASSERT_EQUAL_UINT(1, bus.outStalls);
}
void test_a_bulk_in_clear_halt_repeats_the_failed_status() {
    failSecondOfThree();
    clearHalt(Out);
    clearHalt(Out); // No longer halted: nothing to answer.
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(2, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, 2 * Sector);
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms);
    statusDelivered();
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
}
void test_a_reset_leaves_the_halted_write_without_a_status() {
    failSecondOfThree();
    MSC_BOT_Reset(&device);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    clearHalt(In); // The rest of the host's Reset Recovery.
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
}
void test_a_reset_does_not_repeat_a_failed_status_already_sent() {
    failSecondOfThree();
    clearHalt(Out);
    MSC_BOT_Reset(&device);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    clearHalt(In);
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
}
void test_a_failed_last_chunk_is_answered_at_once() {
    beginWrite(2);
    chunk(Sector, true);
    chunk(Sector, false); // The host has no more data to send.
    TEST_ASSERT_EQUAL_UINT(0, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, Sector);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
}
void test_a_short_chunk_is_answered_at_once() {
    beginWrite(3);
    chunk(512, true); // A short packet ended the host's data stage; the SCSI layer does not store it.
    TEST_ASSERT_EQUAL_UINT(0, bus.stored);
    TEST_ASSERT_EQUAL_UINT(0, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, 3 * Sector);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
}
void test_a_rejected_write_is_answered_failed() {
    assertRejectedWriteIsAnswered();
}
// The 12-byte WRITE is rejected as the 10-byte one is: the host has its data to send either way.
void test_a_rejected_twelve_byte_write_is_answered_failed() {
    assertRejectedWriteIsAnswered(SCSI_WRITE12);
}
void test_a_write_without_the_medium_is_answered_failed() {
    mediumGone = true;
    assertRejectedWriteIsAnswered(SCSI_WRITE10, 0);
    assertRejectedWriteIsAnswered(SCSI_WRITE12, 0);
}
void test_a_write_to_a_protected_medium_is_answered_failed() {
    writeProtected = true;
    assertRejectedWriteIsAnswered(SCSI_WRITE10, 0);
    assertRejectedWriteIsAnswered(SCSI_WRITE12, 0);
}
// A reset ends with the next valid command: the device answers a rejected one as before the reset (fork #65).
void test_a_rejected_write_after_a_reset_is_answered_failed() {
    resetRecovery();
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses); // The reset's own clear-halts ask for no status.
    assertRejectedWriteIsAnswered();
}
void test_a_rejected_write_after_a_reset_and_a_served_one_is_answered_failed() {
    resetRecovery();
    beginWrite(1);
    chunk(Sector, true);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
    assertRejectedWriteIsAnswered();
}
void test_a_rejected_read_is_answered_failed() {
    assertRejectedReadIsAnswered();
}
void test_a_rejected_read_after_a_reset_is_answered_failed() {
    resetRecovery();
    assertRejectedReadIsAnswered();
}
// The host may answer a rejected command with a Reset Recovery in place of the clear-halt: the reset's own
// clear-halts ask for no status then either, and the next command is served.
void test_a_reset_after_a_rejected_command_leaves_it_without_a_status() {
    beginWrite(1, Sectors);
    resetRecovery();
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    beginWrite(1);
    chunk(Sector, true);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
}
void test_a_read_is_sent_sector_by_sector_and_passes() {
    beginRead(2, 0);
    TEST_ASSERT_EQUAL_UINT(Sector, bus.sent);
    dataDelivered(true);
    TEST_ASSERT_EQUAL_UINT(2 * Sector, bus.sent);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    statusDelivered(); // The last of the data: the status follows.
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
    TEST_ASSERT_EQUAL_UINT(0, bus.inStalls);
}
// A read the storage fails after some of its data went out (6.7.2, case 5: the device sends less than the
// host expects). The status must not go out where the host reads data: the device halts Bulk-In, the host
// keeps what it received, clears the pipe and reads the status: failed, the sectors not sent as the residue.
void assertFailedReadIsAnswered(uint32_t sectors, uint32_t sent) {
    const Bus before = bus;
    beginRead(sectors, 0);
    for (uint32_t sector = 1; sector < sent; ++sector) dataDelivered(true);
    dataDelivered(false);
    TEST_ASSERT_EQUAL_UINT(before.sent + sent * Sector, bus.sent);
    TEST_ASSERT_EQUAL_UINT(before.inStalls + 1, bus.inStalls);
    TEST_ASSERT_EQUAL_UINT(before.outStalls, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(before.statuses, bus.statuses);
    TEST_ASSERT_EQUAL_UINT(before.commandArms, bus.commandArms);
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(before.statuses + 1, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, (sectors - sent) * Sector);
    assertNextCommandFollowsTheStatus(before);
    beginWrite(1);
    chunk(Sector, true);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
}
void test_a_failed_read_with_data_still_to_come_halts_bulk_in() {
    assertFailedReadIsAnswered(3, 1);
}
void test_a_failed_read_of_the_last_sector_halts_bulk_in() {
    assertFailedReadIsAnswered(3, 2);
}
// The first sector cannot be read: the command is rejected before any data.
void test_a_failed_read_of_the_first_sector_halts_bulk_in() {
    storageFails = true;
    beginRead(3, 0);
    TEST_ASSERT_EQUAL_UINT(0, bus.sent);
    TEST_ASSERT_EQUAL_UINT(1, bus.inStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, 3 * Sector);
}
// The host clears a halted Bulk-In to read a status the device owes (6.7.1 to 6.7.3). A clear-halt with no
// rejected command waiting is no request for a status: one sent then is read with the next command.
void test_a_bulk_in_clear_halt_with_no_command_waiting_sends_no_status() {
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms);
    beginWrite(1);
    chunk(Sector, true);
    statusDelivered();
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
}
// A host that sends its next command before the reset's clear-halts (not the order of 5.3.4) gets that
// command's status and no other.
void test_a_reset_whose_clear_halts_come_after_the_next_command_sends_no_extra_status() {
    MSC_BOT_Reset(&device);
    beginWrite(1);
    chunk(Sector, true);
    statusDelivered();
    clearHalt(In);
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
}
// The status of a rejected command is sent again while it has not reached the host (a clear-halt flushes
// the pipe), and never after.
void test_a_rejected_commands_status_is_repeated_only_until_it_is_delivered() {
    beginWrite(1, Sectors);
    clearHalt(Out);
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(2, bus.statuses);
    assertStatus(USBD_CSW_CMD_FAILED, Sector);
    statusDelivered();
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(2, bus.statuses);
    beginWrite(1);
    chunk(Sector, true);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
}
void test_a_command_the_device_does_not_serve_fails_without_data() {
    assertUnservedCommandFails(0, false);
}
void test_a_command_the_device_does_not_serve_fails_with_data_from_the_host() {
    assertUnservedCommandFails(Sector, false);
}
void test_a_command_the_device_does_not_serve_fails_with_data_to_the_host() {
    assertUnservedCommandFails(Sector, true);
}
// A command wrapper that is not valid halts both pipes until a Reset Recovery, whatever the host clears
// (6.6.1), after an earlier reset too.
void test_an_invalid_command_after_a_reset_halts_both_pipes_until_the_next_reset() {
    resetRecovery();
    beginInvalid();
    TEST_ASSERT_GREATER_THAN_UINT(0, bus.outStalls);
    TEST_ASSERT_GREATER_THAN_UINT(0, bus.inStalls);
    Bus before = bus;
    clearHalt(In);
    TEST_ASSERT_GREATER_THAN_UINT(before.inStalls, bus.inStalls);
    before = bus;
    clearHalt(Out);
    TEST_ASSERT_GREATER_THAN_UINT(before.outStalls, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    before = bus;
    resetRecovery();
    TEST_ASSERT_EQUAL_UINT(before.outStalls, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(before.inStalls, bus.inStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    beginWrite(1);
    chunk(Sector, true);
    assertStatus(USBD_CSW_CMD_PASSED, 0);
}
// The detach of the disk, asked `waitedMs` into the wait with the bus quiet for `quietMs`.
int detach(uint32_t quietMs, uint32_t waitedMs, bool configured = true) {
    return int(openosc::usb::DiskDetach::verdict(&msc, configured, quietMs, waitedMs));
}
constexpr int Wait = int(openosc::usb::DiskDetach::Verdict::Wait), Detach = int(openosc::usb::DiskDetach::Verdict::Detach),
              Refuse = int(openosc::usb::DiskDetach::Verdict::Refuse);

void test_an_idle_disk_is_detached_once_the_bus_is_quiet() {
    TEST_ASSERT_EQUAL_INT(Wait, detach(19, 0));
    TEST_ASSERT_EQUAL_INT(Detach, detach(20, 0));
    beginWrite(1);
    chunk(Sector, true); // A command served to its status.
    TEST_ASSERT_EQUAL_INT(Wait, detach(19, 500));
    TEST_ASSERT_EQUAL_INT(Detach, detach(20, 500));
    // A host that never set the class up has no transport to wait for.
    TEST_ASSERT_EQUAL_INT(int(openosc::usb::DiskDetach::Verdict::Detach),
                          int(openosc::usb::DiskDetach::verdict(nullptr, false, 20, 0)));
}
// The host keeps the bus busy: no quiet moment comes within the wait.
void test_an_idle_disk_on_a_busy_bus_is_refused_after_the_wait() {
    TEST_ASSERT_EQUAL_INT(Wait, detach(0, 999));
    TEST_ASSERT_EQUAL_INT(Refuse, detach(0, 1000));
}
// A write whose data is still to come would lose that data: the disk is not detached under it.
void test_a_disk_inside_a_write_is_refused_after_the_wait() {
    beginWrite(3);
    chunk(Sector, true);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_DATA_OUT, msc.bot_state);
    TEST_ASSERT_EQUAL_INT(Wait, detach(500, 999));
    TEST_ASSERT_EQUAL_INT(Refuse, detach(500, 1000));
    TEST_ASSERT_EQUAL_INT(Refuse, detach(5000, 5000));
}
// A pulled cable or a suspended bus: the host will not finish the command.
void test_a_disk_inside_a_write_without_a_host_is_detached_after_the_wait() {
    beginWrite(3);
    chunk(Sector, true);
    TEST_ASSERT_EQUAL_INT(Wait, detach(500, 999, false));
    TEST_ASSERT_EQUAL_INT(Detach, detach(500, 1000, false));
}
// After a write that failed the device only waits for the host to clear the pipe and read the status: no
// data can be lost any more, so a host that went silent there does not keep the disk (fork #66).
// The host is silent when the bus has been quiet for the whole wait since the command failed: a working
// host clears the pipe and reads the status within milliseconds of the failure, and must have them.
void assertDetachedOnlyFromASilentHost() {
    TEST_ASSERT_EQUAL_INT(Wait, detach(999, 999));
    TEST_ASSERT_EQUAL_INT(Detach, detach(1000, 0)); // It went silent before the detach was asked for.
    TEST_ASSERT_EQUAL_INT(Detach, detach(1000, 1000));
    TEST_ASSERT_EQUAL_INT(Wait, detach(5, 999));
    TEST_ASSERT_EQUAL_INT(Refuse, detach(5, 1000)); // The command failed 5 ms ago, at the end of the wait.
    TEST_ASSERT_EQUAL_INT(Refuse, detach(999, 1000));
    TEST_ASSERT_EQUAL_INT(Detach, detach(5, 1000, false)); // No host at all.
}
void test_a_disk_whose_write_failed_is_detached_from_a_silent_host() {
    failSecondOfThree();
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_DATA_OUT_HALTED, msc.bot_state);
    assertDetachedOnlyFromASilentHost();
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_FAILED_CSW, msc.bot_state);
    assertDetachedOnlyFromASilentHost();
    statusDelivered();
    TEST_ASSERT_EQUAL_INT(Detach, detach(20, 0)); // The command is complete.
}
// The same for a read that failed inside its data: the host owes only the clear-halt.
void test_a_disk_whose_read_failed_is_detached_from_a_silent_host() {
    beginRead(3, 0);
    dataDelivered(false);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_DATA_IN, msc.bot_state);
    assertDetachedOnlyFromASilentHost();
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_FAILED_CSW, msc.bot_state);
    assertDetachedOnlyFromASilentHost();
}
// A command rejected before its data leaves the transport idle, but it is not complete: the host has yet to
// clear the pipes and read its status.
void test_a_disk_with_a_rejected_command_is_detached_from_a_silent_host() {
    beginWrite(1, Sectors);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
    TEST_ASSERT_EQUAL_INT(Wait, detach(20, 0));
    assertDetachedOnlyFromASilentHost();
    clearHalt(Out);
    clearHalt(In);
    statusDelivered();
    TEST_ASSERT_EQUAL_INT(Detach, detach(20, 0));
}
// After a command wrapper that is not valid both pipes stay halted until the host's Reset Recovery.
void test_a_disk_with_an_invalid_command_is_detached_from_a_silent_host() {
    beginInvalid();
    TEST_ASSERT_EQUAL_INT(Wait, detach(20, 0));
    assertDetachedOnlyFromASilentHost();
    resetRecovery();
    TEST_ASSERT_EQUAL_INT(Detach, detach(20, 0));
}
void test_a_disk_inside_a_read_is_refused_after_the_wait() {
    beginRead(3, 0);
    dataDelivered(true);
    TEST_ASSERT_EQUAL_INT(Wait, detach(500, 999));
    TEST_ASSERT_EQUAL_INT(Refuse, detach(500, 1000));
}
void test_a_stored_chunk_neither_halts_nor_answers() {
    beginWrite(3);
    chunk(Sector, true);
    TEST_ASSERT_EQUAL_UINT(1, bus.stored);
    TEST_ASSERT_EQUAL_UINT(0, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.inStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_failed_chunk_with_data_still_to_come_halts_bulk_out);
    RUN_TEST(test_the_status_waits_for_the_bulk_out_halt_to_be_cleared);
    RUN_TEST(test_the_next_command_is_received_only_after_the_failed_status);
    RUN_TEST(test_the_write_after_a_failed_one_is_served);
    RUN_TEST(test_a_bulk_in_clear_halt_repeats_the_failed_status);
    RUN_TEST(test_a_reset_leaves_the_halted_write_without_a_status);
    RUN_TEST(test_a_reset_does_not_repeat_a_failed_status_already_sent);
    RUN_TEST(test_a_failed_last_chunk_is_answered_at_once);
    RUN_TEST(test_a_short_chunk_is_answered_at_once);
    RUN_TEST(test_a_stored_chunk_neither_halts_nor_answers);
    RUN_TEST(test_an_idle_disk_is_detached_once_the_bus_is_quiet);
    RUN_TEST(test_an_idle_disk_on_a_busy_bus_is_refused_after_the_wait);
    RUN_TEST(test_a_disk_inside_a_write_is_refused_after_the_wait);
    RUN_TEST(test_a_disk_inside_a_write_without_a_host_is_detached_after_the_wait);
    RUN_TEST(test_a_disk_whose_write_failed_is_detached_from_a_silent_host);
    RUN_TEST(test_a_disk_whose_read_failed_is_detached_from_a_silent_host);
    RUN_TEST(test_a_disk_with_a_rejected_command_is_detached_from_a_silent_host);
    RUN_TEST(test_a_disk_with_an_invalid_command_is_detached_from_a_silent_host);
    RUN_TEST(test_a_disk_inside_a_read_is_refused_after_the_wait);
    RUN_TEST(test_a_rejected_write_is_answered_failed);
    RUN_TEST(test_a_rejected_twelve_byte_write_is_answered_failed);
    RUN_TEST(test_a_write_without_the_medium_is_answered_failed);
    RUN_TEST(test_a_write_to_a_protected_medium_is_answered_failed);
    RUN_TEST(test_a_rejected_write_after_a_reset_is_answered_failed);
    RUN_TEST(test_a_rejected_write_after_a_reset_and_a_served_one_is_answered_failed);
    RUN_TEST(test_a_rejected_read_is_answered_failed);
    RUN_TEST(test_a_rejected_read_after_a_reset_is_answered_failed);
    RUN_TEST(test_a_reset_after_a_rejected_command_leaves_it_without_a_status);
    RUN_TEST(test_a_read_is_sent_sector_by_sector_and_passes);
    RUN_TEST(test_a_failed_read_with_data_still_to_come_halts_bulk_in);
    RUN_TEST(test_a_failed_read_of_the_last_sector_halts_bulk_in);
    RUN_TEST(test_a_failed_read_of_the_first_sector_halts_bulk_in);
    RUN_TEST(test_a_bulk_in_clear_halt_with_no_command_waiting_sends_no_status);
    RUN_TEST(test_a_reset_whose_clear_halts_come_after_the_next_command_sends_no_extra_status);
    RUN_TEST(test_a_rejected_commands_status_is_repeated_only_until_it_is_delivered);
    RUN_TEST(test_a_command_the_device_does_not_serve_fails_without_data);
    RUN_TEST(test_a_command_the_device_does_not_serve_fails_with_data_from_the_host);
    RUN_TEST(test_a_command_the_device_does_not_serve_fails_with_data_to_the_host);
    RUN_TEST(test_an_invalid_command_after_a_reset_halts_both_pipes_until_the_next_reset);
    return UNITY_END();
}
