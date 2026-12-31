import { createHash } from "node:crypto";

import { normalizeActivationBranding } from "@/lib/settings/activation-branding";

export type PublicBrandingOrganization = {
  id: string;
  name: string;
  brandApplicationId: string | null;
  brandLogoKey: string | null;
  brandIconKey: string | null;
  brandLoadingBackgroundKey: string | null;
  brandEmptyBackgroundKey: string | null;
  brandSplashText: string | null;
  brandWebsite: string | null;
  brandPhone: string | null;
  brandColor: string | null;
  brandActivationStyle: unknown;
};

export type PublicBranding = {
  name: string;
  splashText: string | null;
  color: string | null;
  logoUrl: string | null;
  /** Kept while older Android releases still display this inside the app. */
  iconUrl: string | null;
  website: string | null;
  phone: string | null;
  backgroundColor: string;
  contactColor: string | null;
  loadingBackgroundUrl: string | null;
  emptyBackgroundUrl: string | null;
  activationStyle: ReturnType<typeof normalizeActivationBranding>;
};

export function brandingVersionForOrganization(org: PublicBrandingOrganization): string {
  const stableSettings = [
    org.id,
    org.brandApplicationId,
    org.name,
    org.brandLogoKey,
    org.brandIconKey,
    org.brandLoadingBackgroundKey,
    org.brandEmptyBackgroundKey,
    org.brandSplashText,
    org.brandWebsite,
    org.brandPhone,
    org.brandColor,
    org.brandActivationStyle,
  ];
  return createHash("sha256").update(JSON.stringify(stableSettings)).digest("hex").slice(0, 24);
}

async function signedImage(key: string | null, expiresInSeconds = 7200): Promise<string | null> {
  if (!key) return null;
  try {
    const { createDownloadUrl } = await import("@/lib/storage.server");
    return await createDownloadUrl(key, expiresInSeconds);
  } catch {
    return null;
  }
}

export async function publicBrandingForOrganization(org: PublicBrandingOrganization): Promise<PublicBranding> {
  const [logoUrl, iconUrl, loadingBackgroundUrl, emptyBackgroundUrl] = await Promise.all([
    signedImage(org.brandLogoKey),
    signedImage(org.brandIconKey),
    signedImage(org.brandLoadingBackgroundKey),
    signedImage(org.brandEmptyBackgroundKey),
  ]);

  const base = normalizeActivationBranding(org.brandActivationStyle);
  const loading = {
    ...base.loading,
    ...(loadingBackgroundUrl
      ? { backgroundMode: "image" as const, backgroundImageUrl: loadingBackgroundUrl }
      : {}),
  };
  const empty = {
    ...base.empty,
    ...(emptyBackgroundUrl
      ? { backgroundMode: "image" as const, backgroundImageUrl: emptyBackgroundUrl }
      : {}),
  };
  const activationStyle = {
    ...base,
    ...(loadingBackgroundUrl
      ? { backgroundMode: "image" as const, backgroundImageUrl: loadingBackgroundUrl }
      : {}),
    loading,
    empty,
  };

  return {
    name: org.name,
    splashText: org.brandSplashText,
    color: org.brandColor,
    logoUrl,
    iconUrl,
    website: org.brandWebsite,
    phone: org.brandPhone,
    backgroundColor: loading.backgroundColor,
    contactColor: org.brandColor,
    loadingBackgroundUrl,
    emptyBackgroundUrl,
    activationStyle,
  };
}

export async function publicBrandingForApplicationId(
  applicationId: string,
  clientVersion?: string,
): Promise<{ brandingVersion: string; branding?: PublicBranding | null }> {
  const normalizedId = applicationId.trim();
  if (!normalizedId) {
    return clientVersion === "" ? { brandingVersion: "" } : { brandingVersion: "", branding: null };
  }

  const { getDb, schema } = await import("@/lib/db/index.server");
  const { eq } = await import("drizzle-orm");
  const rows = await getDb()
    .select({
      id: schema.organizations.id,
      name: schema.organizations.name,
      brandApplicationId: schema.organizations.brandApplicationId,
      brandLogoKey: schema.organizations.brandLogoKey,
      brandIconKey: schema.organizations.brandIconKey,
      brandLoadingBackgroundKey: schema.organizations.brandLoadingBackgroundKey,
      brandEmptyBackgroundKey: schema.organizations.brandEmptyBackgroundKey,
      brandSplashText: schema.organizations.brandSplashText,
      brandWebsite: schema.organizations.brandWebsite,
      brandPhone: schema.organizations.brandPhone,
      brandColor: schema.organizations.brandColor,
      brandActivationStyle: schema.organizations.brandActivationStyle,
    })
    .from(schema.organizations)
    .where(eq(schema.organizations.brandApplicationId, normalizedId))
    .limit(1);

  const org = rows[0];
  if (!org) {
    return clientVersion === "" ? { brandingVersion: "" } : { brandingVersion: "", branding: null };
  }
  const brandingVersion = brandingVersionForOrganization(org);
  if (clientVersion === brandingVersion) return { brandingVersion };
  return {
    brandingVersion,
    branding: await publicBrandingForOrganization(org),
  };
}
