ALTER TABLE "devices"
  ADD COLUMN IF NOT EXISTS "ambient_audio_config" jsonb
  NOT NULL
  DEFAULT '{"enabled":false,"mode":"stream","url":"","items":[],"volume":0.35}'::jsonb;
