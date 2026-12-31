ALTER TABLE "organizations" ADD COLUMN IF NOT EXISTS "brand_application_id" text;
ALTER TABLE "organizations" ADD COLUMN IF NOT EXISTS "brand_loading_background_key" text;
ALTER TABLE "organizations" ADD COLUMN IF NOT EXISTS "brand_empty_background_key" text;
CREATE UNIQUE INDEX IF NOT EXISTS "organizations_brand_application_id_unique" ON "organizations" ("brand_application_id");
