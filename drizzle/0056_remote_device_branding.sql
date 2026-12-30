ALTER TABLE "organizations" ADD COLUMN IF NOT EXISTS "brand_icon_key" text;
ALTER TABLE "organizations" ADD COLUMN IF NOT EXISTS "brand_website" text;
ALTER TABLE "organizations" ADD COLUMN IF NOT EXISTS "brand_phone" text;
