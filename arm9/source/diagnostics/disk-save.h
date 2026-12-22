#pragma once

enum class DiskSave { Idle, Pending, Banked, Interrupted, Unknown, ReadError, MountError };
DiskSave CheckDiskSave();
