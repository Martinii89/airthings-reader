CREATE TABLE IF NOT EXISTS "readings" (
	"ts" timestamp with time zone NOT NULL,
	"humidity_pct" real,
	"radon_sta" integer,
	"radon_lta" integer,
	"temperature_c" real,
	"pressure_hpa" real,
	"co2_ppm" real,
	"voc_ppb" real,
	CONSTRAINT "readings_pkey" PRIMARY KEY("ts")
);
--> statement-breakpoint
CREATE OR REPLACE VIEW "public"."readings_daily" AS (
  SELECT
    date_trunc('day', ts)             AS day,
    avg(humidity_pct)::real           AS humidity_pct,
    avg(temperature_c)::real          AS temperature_c,
    avg(pressure_hpa)::real           AS pressure_hpa,
    avg(co2_ppm)::real                AS co2_ppm,
    avg(voc_ppb)::real                AS voc_ppb,
    max(radon_sta)                    AS radon_sta_day_max,
    max(radon_lta)                    AS radon_lta_day_max
  FROM readings
  GROUP BY 1
);--> statement-breakpoint
CREATE OR REPLACE VIEW "public"."readings_hourly" AS (
  SELECT
    date_trunc('hour', ts)            AS hour,
    avg(humidity_pct)::real           AS humidity_pct,
    avg(temperature_c)::real          AS temperature_c,
    avg(pressure_hpa)::real           AS pressure_hpa,
    avg(co2_ppm)::real                AS co2_ppm,
    avg(voc_ppb)::real                AS voc_ppb,
    max(radon_sta)                    AS radon_sta_hour_max,
    max(radon_lta)                    AS radon_lta_hour_max
  FROM readings
  GROUP BY 1
);