# Setting up cloud saving

<!-- Added 2026-12-24 for gnucash-shunk-ext. -->

This fork of GnuCash can keep a copy of each file in an S3 bucket that you control, so that you can
work on the same file from several computers. This explains how to set it up. It is new and still
being tested, so keep a separate backup of your files.

## How it works

- Each file stays on your computer, as it always has. GnuCash also keeps a copy in the bucket.
- When you open a file, GnuCash checks the bucket first. If the copy there is newer, GnuCash moves the
  file on this computer into a `history` folder next to it, then downloads the newer one and opens it.
- When you save, GnuCash saves on this computer, then in the bucket. The copy that was in the bucket
  goes into the bucket's `history` folder first. An auto-save goes to the bucket 30 minutes later, at
  most once every 30 minutes.
- If another computer changed the copy in the bucket since this one last saved there, GnuCash asks
  which version to keep. The other version goes into a `history` folder.
- If you quit with changes that aren't in the bucket yet, GnuCash asks whether to save them there.

Limits:

- Use one computer at a time. GnuCash doesn't lock the file in the bucket, so two computers working
  at once will ask you to choose one version.
- Only XML files work, not SQLite or database files.
- Files are matched by name. Give the file the same name on every computer (the folder doesn't matter),
  and don't keep two different files with the same name.

## 1. Make a bucket

Any service that works with Amazon S3 will do. On Amazon S3:

1. Create a bucket. Keep **Block all public access** on.
2. Turn on **Bucket Versioning**. GnuCash keeps its own history, but versioning also keeps every
   version of every file in the bucket, which protects against mistakes.
3. Note the bucket's name and region, such as `us-east-1`.

## 2. Choose how GnuCash signs in

There are two ways:

- **An access key** works with most S3 services and is the simpler setup. The key is long-lived, so
  anyone who copies it can use the bucket until you delete it.
- **Google** works only with Amazon S3. You sign in with your Google account in the browser, and AWS
  exchanges that for credentials that last an hour. No AWS key is kept on your computers. It needs more
  setup: a Google client and an AWS role.

### Either way: what GnuCash needs in the bucket

GnuCash reads and writes files, and lists the bucket so that it can tell a missing file from a missing
bucket. It never deletes anything. This is enough, with `BUCKET` replaced by your bucket's name:

```json
{
  "Version": "2012-10-17",
  "Statement": [
    {
      "Effect": "Allow",
      "Action": "s3:ListBucket",
      "Resource": "arn:aws:s3:::BUCKET"
    },
    {
      "Effect": "Allow",
      "Action": ["s3:GetObject", "s3:PutObject"],
      "Resource": "arn:aws:s3:::BUCKET/*"
    }
  ]
}
```

To keep GnuCash in one folder of the bucket, end the second `Resource` with `/FOLDER/*` instead of `/*`.

### 3a. With an access key

1. In AWS IAM, create a user for GnuCash, with only the policy above.
2. Create an access key for that user. Keep the secret somewhere safe until you have entered it in
   GnuCash; AWS shows it only once.

### 3b. With Google

**A Google client.** This tells Google which app is asking you to sign in.

1. In the [Google Cloud console](https://console.cloud.google.com/), create a project for GnuCash.
2. Under **Google Auth Platform**, set up the consent screen. Choose **External**, and add your own
   Google account as a test user. GnuCash asks only for `openid` and `email`, so you don't need
   Google's review.
3. Under **Clients**, create a client of the type **Desktop app**. Note its client ID, which ends in
   `.apps.googleusercontent.com`, and its client secret.

Every copy of a desktop app has the same client secret, so it isn't really secret, but don't publish it.
Use a separate client for GnuCash, not one shared with other apps.

**An AWS role.** This is what your Google sign-in is exchanged for.

1. In AWS IAM, create a role with a **custom trust policy** like the one below.
2. Give the role the bucket policy above as its permissions.
3. Leave its maximum session length at one hour.
4. Note the role's ARN, such as `arn:aws:iam::123456789012:role/gnucash`.

Replace `CLIENT_ID` with your Google client ID, and `GOOGLE_ACCOUNT_ID` with your Google account ID:

```json
{
  "Version": "2012-10-17",
  "Statement": [
    {
      "Effect": "Allow",
      "Principal": { "Federated": "accounts.google.com" },
      "Action": "sts:AssumeRoleWithWebIdentity",
      "Condition": {
        "StringEquals": {
          "accounts.google.com:aud": "CLIENT_ID",
          "accounts.google.com:oaud": "CLIENT_ID",
          "accounts.google.com:sub": ["GOOGLE_ACCOUNT_ID"]
        }
      }
    }
  ]
}
```

**Always list the Google account IDs.** A role that checks only the client ID lets in anyone with a
Google account, because anyone can sign in to your Google client. To let more people in, add their IDs
to the `sub` list.

Your Google account ID is a long number, not your email address. To find it, finish the setup in
GnuCash (step 4) and press **Sign In with Google**. If AWS doesn't let you in yet, GnuCash's message
gives your Google account ID. The Cloud page shows it too, once you have signed in.

## 4. Set up GnuCash

On each computer, open **Edit > Preferences** and choose **Cloud**.

1. Fill in **Endpoint**, **Region** and **Bucket**. For Amazon S3, the endpoint is
   `https://s3.REGION.amazonaws.com`, such as `https://s3.us-east-1.amazonaws.com`. **Folder** is
   optional.
2. Choose how to sign in:
   - **Sign in with an access key:** enter the **Access key ID**, then the **Secret access key**, and
     press **Save Secret**.
   - **Sign in with Google:** enter the **Google client ID**, then the **Client secret**, and press
     **Save Client Secret**. Enter the **AWS role ARN**. Then press **Sign In with Google**, and sign in
     in the browser page that opens.
3. Press **Test Connection**. It should say that GnuCash can reach the bucket.
4. Turn on **Save files to the cloud, as well as on this computer**.

Secrets and the Google sign-in are kept in the computer's credential storage, never in GnuCash's
settings or files: Credential Manager on Windows, Keychain on macOS, and the Secret Service on Linux.
So each computer needs its secret, or its own sign-in, entered once.

To start on a second computer, set it up the same way. GnuCash can't yet choose a file from the bucket,
so copy the file to the new computer once by hand, from the first computer or from the bucket, and open
it there with **File > Open**. GnuCash sees that it is the same as the copy in the bucket, or gets the
newer one, and keeps the two computers in step from then on.

## Signing in with Google, after setup

- GnuCash keeps you signed in. It renews AWS credentials every hour by itself, including for saves
  that happen while you aren't there.
- GnuCash opens the browser only when you open or save a file, or use the Cloud page, and only if the
  sign-in has ended. A save that waits for an auto-save never opens it; if it can't sign in, it says so,
  and the next save that you make signs in again.
- Google ends a sign-in if you remove GnuCash's access in your Google account, or if it isn't used for
  six months.
- **Sign Out** on the Cloud page forgets the sign-in on this computer, and asks Google to end it.

## If something goes wrong

| Message | What to do |
| --- | --- |
| The secret access key, or the Google client secret, isn't saved on this computer | Enter it on the Cloud page, and press the button next to it. |
| AWS doesn't let … use the role | Add the Google account ID in the message to the role's `sub` list, and check that the role's `aud` and `oaud` are this client ID. |
| The store refused access to the file | The access key's user, or the role, lacks the bucket policy above, or the policy names another bucket or folder. |
| There is no bucket named … | Check the bucket name and region. |
| The bucket is in another region | Change the region to the one in the message, and the endpoint to match. |
| This computer's clock is wrong | Set the computer's clock to the right time. |
| Google doesn't accept the client ID or its secret | Copy both again from the Google Cloud console. |

Your changes are always saved on the computer first, so a failure to reach the bucket never loses them.
Save again, or quit, to try again.
