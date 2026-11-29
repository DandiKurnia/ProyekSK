export interface ClassOption {
  class_id: string;
  name: string;
}

export interface DeviceInfo {
  device_id: string;
  name: string;
  type: string;
  status: string;
  last_seen_at: string | null;
  stale: boolean;
}

export interface RecentItem {
  attendance_id: string;
  student_id: string;
  student_name: string | null;
  status: string;
  check_in_at: string;
  face_confidence: number | null;
  fingerprint_slot: number | null;
}

export interface RosterItem {
  student_id: string;
  full_name: string | null;
  status: string;
  check_in_at: string | null;
  check_out_at: string | null;
}

export interface FireEventItem {
  event_id: string;
  device_id: string;
  is_flame: boolean;
  adc_value: number | null;
  created_at: string;
}

export interface FireSummary {
  is_flame: boolean | null;
  adc_value: number | null;
  device_id: string | null;
  device_name: string | null;
  updated_at: string | null;
  last_seen_at: string | null;
  stale: boolean;
  table_ready: boolean;
  recent_events: FireEventItem[];
}

export interface OverviewSummary {
  date: string;
  class_id: string;
  classes: ClassOption[];
  total: number;
  present: number;
  late: number;
  absent: number;
  failed: number;
  expired: number;
  seats: { total: number; occupied: number; empty: number; unknown: number };
  devices: DeviceInfo[];
  recent: RecentItem[];
  roster: RosterItem[];
  device_offline_seconds: number;
  fire: FireSummary;
}
